#include "cursor.h"
#include "pager.h"
#include "schema.h"
#include "table.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static Column make_column(const char *name, uint8_t type, uint8_t is_pk) {
    Column col;
    memset(&col, 0, sizeof(col));
    strncpy(col.name, name, SCHEMA_NAME_SIZE - 1);
    col.type = type;
    col.width = (type == COL_INT) ? COL_INT_WIDTH : COL_TEXT_WIDTH;
    col.primary_key = is_pk;
    return col;
}

int main(int argc, char *argv[]) {
    const char *db_path = (argc >= 2) ? argv[1] : "cursor_m3c.db";
    remove(db_path);

    Pager pager;
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    /* Create two tables: students (40-byte rows -> 99 slots/page) and products */
    TableSchema students;
    memset(&students, 0, sizeof(students));
    strcpy(students.name, "students");
    students.column_count = 3;
    students.columns[0] = make_column("id", COL_INT, 1);
    students.columns[1] = make_column("name", COL_TEXT, 0);
    students.columns[2] = make_column("age", COL_INT, 0);
    assert(catalog_add(&pager, &students) == CATALOG_OK);

    TableSchema products;
    memset(&products, 0, sizeof(products));
    strcpy(products.name, "products");
    products.column_count = 2;
    products.columns[0] = make_column("id", COL_INT, 1);
    products.columns[1] = make_column("price", COL_INT, 0);
    assert(catalog_add(&pager, &products) == CATALOG_OK);

    /* Insert 250 students (spans 3 linked data pages) */
    const int total_students = 250;
    RowLocation loc_first, loc_mid, loc_boundary;

    for (int i = 0; i < total_students; i++) {
        char name_buf[COL_TEXT_WIDTH];
        snprintf(name_buf, sizeof(name_buf), "Student_%03d", i);
        Row row = { 3, { value_int(1000 + i), value_text(name_buf), value_int(18 + (i % 10)) } };
        RowLocation loc;
        assert(table_insert_row(&pager, &students, &row, &loc) == TABLE_OK);

        if (i == 0)   loc_first = loc;
        if (i == 98)  loc_boundary = loc; /* last slot on first data page */
        if (i == 150) loc_mid = loc;
    }

    /* Confirm multiple data pages were allocated */
    assert(students.first_data_page != students.last_data_page);

    /* Delete 3 students across page boundaries */
    assert(table_delete_row(&pager, &students, loc_first) == TABLE_OK);
    assert(table_delete_row(&pager, &students, loc_boundary) == TABLE_OK);
    assert(table_delete_row(&pager, &students, loc_mid) == TABLE_OK);

    /* Insert 15 products */
    for (int i = 0; i < 15; i++) {
        Row row = { 2, { value_int(500 + i), value_int(100 * (i + 1)) } };
        assert(table_insert_row(&pager, &products, &row, NULL) == TABLE_OK);
    }

    pager_close(&pager);

    /* Reopen DB and full-scan both tables using Cursor */
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    TableSchema loaded_students, loaded_products;
    assert(catalog_find(&pager, "students", &loaded_students) == CATALOG_OK);
    assert(catalog_find(&pager, "products", &loaded_products) == CATALOG_OK);

    Cursor cursor;
    assert(cursor_open(&cursor, &pager, &loaded_students) == 0);

    int scanned_students = 0;
    while (!cursor_at_end(&cursor)) {
        Row row;
        assert(cursor_read(&cursor, &row, NULL) == 0);
        int id = row.values[0].int_val;
        /* Deleted IDs (1000, 1098, 1150) must never appear */
        assert(id != 1000 && id != 1098 && id != 1150);
        scanned_students++;
        assert(cursor_next(&cursor) == 0);
    }
    assert(scanned_students == total_students - 3);

    /* Scan products table */
    assert(cursor_open(&cursor, &pager, &loaded_products) == 0);
    int scanned_products = 0;
    while (!cursor_at_end(&cursor)) {
        Row row;
        assert(cursor_read(&cursor, &row, NULL) == 0);
        assert(row.values[0].int_val == 500 + scanned_products);
        assert(row.values[1].int_val == 100 * (scanned_products + 1));
        scanned_products++;
        assert(cursor_next(&cursor) == 0);
    }
    assert(scanned_products == 15);

    pager_close(&pager);
    printf("Scanned %d active students (across pages %u..%u) and %d products.\n",
           scanned_students,
           loaded_students.first_data_page,
           loaded_students.last_data_page,
           scanned_products);
    printf("All M3c cursor multi-page scan tests passed!\n");
    return 0;
}
