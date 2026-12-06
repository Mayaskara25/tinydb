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
    const char *db_path = (argc >= 2) ? argv[1] : "table_m3b.db";
    remove(db_path);

    /* 1. Open DB, init catalog, create two different tables */
    Pager pager;
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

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

    /* 2. Insert rows into both tables */
    Row s1 = { 3, { value_int(101), value_text("Alice"), value_int(19) } };
    Row s2 = { 3, { value_int(102), value_text("Bob"),   value_int(21) } };
    Row p1 = { 2, { value_int(501), value_int(250) } };

    RowLocation loc_s1, loc_s2, loc_p1;
    assert(table_insert_row(&pager, &students, &s1, &loc_s1) == TABLE_OK);
    assert(table_insert_row(&pager, &students, &s2, &loc_s2) == TABLE_OK);
    assert(table_insert_row(&pager, &products, &p1, &loc_p1) == TABLE_OK);

    /* Students and products should live on separate data pages */
    assert(loc_s1.page_id == loc_s2.page_id);
    assert(loc_s1.slot_index == 0 && loc_s2.slot_index == 1);
    assert(loc_p1.page_id != loc_s1.page_id);
    assert(loc_p1.slot_index == 0);

    /* 3. Type mismatch must be rejected cleanly */
    Row bad_row = { 2, { value_text("not_an_int"), value_int(10) } };
    assert(table_insert_row(&pager, &products, &bad_row, NULL) == TABLE_ERR);

    /* 4. Delete Alice (slot 0); Bob (slot 1) must stay at slot 1 unshifted */
    assert(table_delete_row(&pager, &students, loc_s1) == TABLE_OK);
    assert(table_delete_row(&pager, &students, loc_s1) == TABLE_ERR_DELETED);

    pager_close(&pager);

    /* 5. Reopen DB and verify tombstone + remaining rows persisted */
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    TableSchema loaded_students, loaded_products;
    assert(catalog_find(&pager, "students", &loaded_students) == CATALOG_OK);
    assert(catalog_find(&pager, "products", &loaded_products) == CATALOG_OK);

    Row out;
    /* Deleted row returns TABLE_ERR_DELETED */
    assert(table_read_row(&pager, &loaded_students, loc_s1, &out) == TABLE_ERR_DELETED);

    /* Bob is still readable at his original RowLocation */
    assert(table_read_row(&pager, &loaded_students, loc_s2, &out) == TABLE_OK);
    assert(out.values[0].int_val == 102);
    assert(strcmp(out.values[1].text_val, "Bob") == 0);
    assert(out.values[2].int_val == 21);

    assert(table_read_row(&pager, &loaded_products, loc_p1, &out) == TABLE_OK);
    assert(out.values[0].int_val == 501);
    assert(out.values[1].int_val == 250);

    pager_close(&pager);
    printf("All M3b table row encoding, data page & delete tests passed!\n");
    return 0;
}
