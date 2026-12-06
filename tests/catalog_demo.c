#include "pager.h"
#include "schema.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void print_schema(const TableSchema *schema) {
    printf("Table '%s' (%u columns, row_size=%u bytes, pages=[%u..%u], idx_root=%u)\n",
           schema->name,
           schema->column_count,
           schema_row_size(schema),
           schema->first_data_page,
           schema->last_data_page,
           schema->index_root_page);

    for (uint8_t i = 0; i < schema->column_count; i++) {
        const Column *col = &schema->columns[i];
        const char *type_name = (col->type == COL_INT) ? "INT" : "TEXT";
        printf("  - %-12s %-4s width=%u%s\n",
               col->name,
               type_name,
               col->width,
               col->primary_key ? " PRIMARY KEY" : "");
    }
}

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
    const char *db_path = (argc >= 2) ? argv[1] : "catalog_m3.db";

    /* Start from a clean file so the test is repeatable */
    remove(db_path);

    /* 1. Open database and initialize catalog on page 1 */
    Pager pager;
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    uint32_t table_count = 99;
    assert(catalog_count(&pager, &table_count) == CATALOG_OK);
    assert(table_count == 0);

    /* 2. Add two distinct tables: students and products */
    TableSchema students;
    memset(&students, 0, sizeof(students));
    strcpy(students.name, "students");
    students.column_count = 3;
    students.columns[0] = make_column("id", COL_INT, 1);
    students.columns[1] = make_column("name", COL_TEXT, 0);
    students.columns[2] = make_column("age", COL_INT, 0);

    TableSchema products;
    memset(&products, 0, sizeof(products));
    strcpy(products.name, "products");
    products.column_count = 2;
    products.columns[0] = make_column("id", COL_INT, 1);
    products.columns[1] = make_column("price", COL_INT, 0);

    assert(catalog_add(&pager, &students) == CATALOG_OK);
    assert(catalog_add(&pager, &products) == CATALOG_OK);

    /* Duplicate table name must be rejected */
    assert(catalog_add(&pager, &students) == CATALOG_ERR_DUPLICATE);

    /* Update page pointers on students and verify catalog_update works */
    students.first_data_page = 2;
    students.last_data_page = 5;
    students.index_root_page = 6;
    assert(catalog_update(&pager, &students) == CATALOG_OK);

    pager_close(&pager);

    /* 3. Reopen database from disk and verify persistence */
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);
    assert(catalog_count(&pager, &table_count) == CATALOG_OK);
    assert(table_count == 2);

    printf("Loaded %u tables from '%s':\n", table_count, db_path);
    for (uint32_t i = 0; i < table_count; i++) {
        TableSchema loaded;
        assert(catalog_get(&pager, i, &loaded) == CATALOG_OK);
        print_schema(&loaded);
    }

    /* Verify lookup by name and persisted fields */
    TableSchema found;
    assert(catalog_find(&pager, "students", &found) == CATALOG_OK);
    assert(found.column_count == 3);
    assert(found.first_data_page == 2);
    assert(found.last_data_page == 5);
    assert(found.index_root_page == 6);
    assert(schema_row_size(&found) == 40); /* 4 + 32 + 4 */
    assert(schema_primary_key_index(&found) == 0);

    assert(catalog_find(&pager, "products", &found) == CATALOG_OK);
    assert(found.column_count == 2);
    assert(schema_row_size(&found) == 8); /* 4 + 4 */

    assert(catalog_find(&pager, "missing_table", &found) == CATALOG_ERR_NOT_FOUND);

    pager_close(&pager);
    printf("All M3a catalog tests passed!\n");
    return 0;
}
