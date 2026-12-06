#define _POSIX_C_SOURCE 200809L
#include "btree.h"
#include "cursor.h"
#include "pager.h"
#include "parser.h"
#include "schema.h"
#include "table.h"
#include "transaction.h"
#include "vm.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static double now_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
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

int main(void) {
    const char *db_path = "bench_m8.db";
    const char *wal_path = "bench_m8.db-wal";
    const int total_rows = 5000;
    const int lookup_trials = 200;

    remove(db_path);
    remove(wal_path);

    Pager pager;
    TransactionManager tm;
    assert(pager_open(&pager, db_path) == 0);
    assert(tx_init(&tm, &pager, db_path, NULL) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    /* Create a generic 5000-row table inside one WAL transaction */
    TableSchema records;
    memset(&records, 0, sizeof(records));
    strcpy(records.name, "records");
    records.column_count = 3;
    records.columns[0] = make_column("id", COL_INT, 1);
    records.columns[1] = make_column("label", COL_TEXT, 0);
    records.columns[2] = make_column("score", COL_INT, 0);
    assert(catalog_add(&pager, &records) == CATALOG_OK);

    double t0 = now_ms();
    assert(tx_begin(&tm) == 0);
    for (int i = 1; i <= total_rows; i++) {
        char label[COL_TEXT_WIDTH];
        snprintf(label, sizeof(label), "row_%05d", i);
        Row row = { 3, { value_int(i), value_text(label), value_int(i * 10) } };
        RowLocation loc;
        assert(table_insert_row(&pager, &records, &row, &loc) == TABLE_OK);
        assert(btree_insert(&pager, &records.index_root_page, i, loc) == BTREE_OK);
    }
    assert(catalog_update(&pager, &records) == CATALOG_OK);
    assert(tx_commit(&tm) == 0);
    double insert_ms = now_ms() - t0;

    /* Prepare deterministic lookup keys spread across the entire table */
    int32_t keys[200];
    for (int i = 0; i < lookup_trials; i++) {
        keys[i] = ((i * 997) % total_rows) + 1;
    }

    /* Benchmark 1: Full Table Scan (Cursor) for 200 point lookups */
    t0 = now_ms();
    int found_scan = 0;
    for (int i = 0; i < lookup_trials; i++) {
        Cursor cursor;
        assert(cursor_open(&cursor, &pager, &records) == 0);
        while (!cursor_at_end(&cursor)) {
            Row row;
            assert(cursor_read(&cursor, &row, NULL) == 0);
            if (row.values[0].int_val == keys[i]) {
                found_scan++;
                break;
            }
            assert(cursor_next(&cursor) == 0);
        }
    }
    double scan_ms = now_ms() - t0;
    assert(found_scan == lookup_trials);

    /* Benchmark 2: B+ Tree Index Lookup for the same 200 point lookups */
    t0 = now_ms();
    int found_index = 0;
    for (int i = 0; i < lookup_trials; i++) {
        RowLocation loc;
        Row row;
        assert(btree_search(&pager, records.index_root_page, keys[i], &loc) == BTREE_OK);
        assert(table_read_row(&pager, &records, loc, &row) == TABLE_OK);
        assert(row.values[0].int_val == keys[i]);
        found_index++;
    }
    double index_ms = now_ms() - t0;
    assert(found_index == lookup_trials);

    /* Benchmark 3: SQL Direct Executor vs Bytecode VM on the same 200 indexed lookups */
    t0 = now_ms();
    for (int i = 0; i < lookup_trials; i++) {
        char sql[96];
        snprintf(sql, sizeof(sql), "SELECT * FROM records WHERE id = %d;", keys[i]);
        Statement stmt;
        int count = 0;
        assert(sql_parse(sql, &stmt, NULL, 0) == 0);
        assert(sql_execute_direct(&pager, &stmt, NULL, &count) == 0);
        assert(count == 1);
    }
    double direct_sql_ms = now_ms() - t0;

    t0 = now_ms();
    for (int i = 0; i < lookup_trials; i++) {
        char sql[96];
        snprintf(sql, sizeof(sql), "SELECT * FROM records WHERE id = %d;", keys[i]);
        int count = 0;
        assert(vm_run_sql(&pager, sql, NULL, &count) == 0);
        assert(count == 1);
    }
    double vm_sql_ms = now_ms() - t0;

    printf("=== TinyDB M8 Benchmark (%d rows, %d point lookups) ===\n",
           total_rows, lookup_trials);
    printf("Bulk insert (%d rows in 1 WAL tx): %.2f ms (%.1f rows/sec)\n",
           total_rows, insert_ms, (total_rows / (insert_ms / 1000.0)));
    printf("Full Table Scan (%d lookups):       %.2f ms (%.1f us/lookup)\n",
           lookup_trials, scan_ms, (scan_ms * 1000.0) / lookup_trials);
    printf("B+ Tree Index   (%d lookups):       %.2f ms (%.1f us/lookup)\n",
           lookup_trials, index_ms, (index_ms * 1000.0) / lookup_trials);
    if (index_ms > 0.0) {
        printf("Index speedup over full scan:        %.1fx faster\n", scan_ms / index_ms);
    }
    printf("SQL Direct Executor (%d lookups):   %.2f ms\n", lookup_trials, direct_sql_ms);
    printf("SQL Bytecode VM     (%d lookups):   %.2f ms\n", lookup_trials, vm_sql_ms);

    tx_close(&tm);
    pager_close(&pager);
    remove(db_path);
    remove(wal_path);
    return 0;
}
