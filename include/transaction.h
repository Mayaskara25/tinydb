#ifndef TRANSACTION_H
#define TRANSACTION_H

#include "pager.h"
#include "wal.h"
#include <stddef.h>
#include <stdint.h>

/* A single dirty page buffered in memory during an active transaction */
typedef struct {
    uint32_t page_id;
    uint8_t data[PAGE_SIZE];
} DirtyPage;

/*
 * TransactionManager sits between the VM/storage layers and the raw Pager.
 *
 * When a transaction is active (tx_begin):
 *   - All page writes/allocations go to an in-memory dirty buffer, NOT the .db file.
 *   - Reads check the dirty buffer first so the transaction sees its own changes.
 *   - tx_rollback() simply discards the dirty buffer (instant atomic rollback).
 *   - tx_commit() writes all dirty pages + COMMIT to <db>-wal, fsyncs the WAL,
 *     checkpoints pages into the .db file, fsyncs the .db file, and resets the WAL.
 */
typedef struct {
    Pager *pager;
    Wal wal;
    int active;
    uint32_t next_tx_id;
    uint32_t current_tx_id;
    uint32_t saved_page_count;

    DirtyPage *dirty_pages;
    size_t dirty_count;
    size_t dirty_cap;
} TransactionManager;

/*
 * Initialize TransactionManager for `pager` and `db_path`:
 *   - Opens `<db_path>-wal`
 *   - Replays any committed transactions left over from a prior crash
 *   - Attaches page hooks to `pager`
 */
int tx_init(TransactionManager *tm, Pager *pager, const char *db_path, int *out_recovered_tx);

/* Detach hooks from pager, free memory, and close WAL. */
void tx_close(TransactionManager *tm);

/* Begin an explicit transaction. Returns -1 if a transaction is already active. */
int tx_begin(TransactionManager *tm);

/* Durably commit the active transaction (WAL -> fsync -> checkpoint -> reset WAL). */
int tx_commit(TransactionManager *tm);

/* Abort the active transaction, discarding all uncommitted page writes/allocations. */
int tx_rollback(TransactionManager *tm);

/*
 * Test helper: flush dirty pages to the WAL (optionally with or without the
 * COMMIT marker) and drop in-memory state WITHOUT checkpointing to the .db file.
 * Used by tests/tx_demo.c to deterministically simulate a crash before checkpoint.
 */
int tx_simulate_crash_in_wal(TransactionManager *tm, int write_commit_marker);

#endif
