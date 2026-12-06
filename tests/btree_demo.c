#include "btree.h"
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
    const char *db_path = (argc >= 2) ? argv[1] : "btree_m4.db";
    remove(db_path);

    Pager pager;
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    /* Register a generic table `items` with an INT PRIMARY KEY */
    TableSchema items;
    memset(&items, 0, sizeof(items));
    strcpy(items.name, "items");
    items.column_count = 2;
    items.columns[0] = make_column("id", COL_INT, 1);
    items.columns[1] = make_column("label", COL_TEXT, 0);
    assert(catalog_add(&pager, &items) == CATALOG_OK);

    /*
     * Insert 1200 keys in scrambled order to force:
     *   - many leaf splits
     *   - internal node splits
     *   - multiple root splits (height >= 3)
     */
    const int total_keys = 1200;
    for (int i = 0; i < total_keys; i++) {
        /* Deterministic pseudo-random permutation (137 is coprime to 1200) */
        int32_t key = (i * 137) % total_keys + 1;
        char label[COL_TEXT_WIDTH];
        snprintf(label, sizeof(label), "item_%04d", key);

        Row row = { 2, { value_int(key), value_text(label) } };
        RowLocation loc;
        assert(table_insert_row(&pager, &items, &row, &loc) == TABLE_OK);
        assert(btree_insert(&pager, &items.index_root_page, key, loc) == BTREE_OK);
    }

    /* Persist updated index_root_page in catalog */
    assert(catalog_update(&pager, &items) == CATALOG_OK);

    /* Duplicate key must be rejected */
    RowLocation dummy = { 0, 0 };
    assert(btree_insert(&pager, &items.index_root_page, 42, dummy) == BTREE_ERR_DUPLICATE);

    /* Verify full tree integrity before close */
    uint32_t verified_count = 0;
    assert(btree_verify(&pager, items.index_root_page, &verified_count) == BTREE_OK);
    assert(verified_count == (uint32_t)total_keys);

    /* Delete every 10th key from both table and B+ tree */
    int deleted_count = 0;
    for (int32_t key = 10; key <= total_keys; key += 10) {
        RowLocation loc;
        assert(btree_search(&pager, items.index_root_page, key, &loc) == BTREE_OK);
        assert(table_delete_row(&pager, &items, loc) == TABLE_OK);
        assert(btree_delete(&pager, items.index_root_page, key) == BTREE_OK);
        deleted_count++;
    }

    pager_close(&pager);

    /* Reopen DB and verify every remaining key + tree integrity */
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    TableSchema loaded;
    assert(catalog_find(&pager, "items", &loaded) == CATALOG_OK);
    assert(loaded.index_root_page != 0);

    assert(btree_verify(&pager, loaded.index_root_page, &verified_count) == BTREE_OK);
    assert(verified_count == (uint32_t)(total_keys - deleted_count));

    for (int32_t key = 1; key <= total_keys; key++) {
        RowLocation loc;
        int rc = btree_search(&pager, loaded.index_root_page, key, &loc);
        if (key % 10 == 0) {
            assert(rc == BTREE_ERR_NOT_FOUND);
        } else {
            assert(rc == BTREE_OK);
            Row row;
            assert(table_read_row(&pager, &loaded, loc, &row) == TABLE_OK);
            assert(row.values[0].int_val == key);
        }
    }

    pager_close(&pager);
    printf("Verified %u keys in B+ tree (root page %u, %d deleted).\n",
           verified_count, loaded.index_root_page, deleted_count);
    printf("All M4 B+ tree index tests passed!\n");
    return 0;
}
