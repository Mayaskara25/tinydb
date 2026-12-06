#include "transaction.h"
#include <stdlib.h>
#include <string.h>

/* Find a dirty page by page_id in the active transaction buffer, or NULL if absent. */
static DirtyPage *find_dirty_page(TransactionManager *tm, uint32_t page_id) {
    for (size_t i = 0; i < tm->dirty_count; i++) {
        if (tm->dirty_pages[i].page_id == page_id) {
            return &tm->dirty_pages[i];
        }
    }
    return NULL;
}

/* Store or update `page_id` in the active transaction's dirty buffer. */
static int buffer_dirty_page(TransactionManager *tm,
                             uint32_t page_id,
                             const uint8_t data[PAGE_SIZE]) {
    DirtyPage *existing = find_dirty_page(tm, page_id);
    if (existing != NULL) {
        memcpy(existing->data, data, PAGE_SIZE);
        return 0;
    }

    if (tm->dirty_count == tm->dirty_cap) {
        size_t new_cap = (tm->dirty_cap == 0) ? 16 : tm->dirty_cap * 2;
        DirtyPage *grown = realloc(tm->dirty_pages, new_cap * sizeof(DirtyPage));
        if (grown == NULL) {
            return -1;
        }
        tm->dirty_pages = grown;
        tm->dirty_cap = new_cap;
    }

    DirtyPage *slot = &tm->dirty_pages[tm->dirty_count++];
    slot->page_id = page_id;
    memcpy(slot->data, data, PAGE_SIZE);
    return 0;
}

/* --- Pager interception hooks --- */

static int tx_read_hook(void *ctx, uint32_t page_id, uint8_t buffer[PAGE_SIZE]) {
    TransactionManager *tm = (TransactionManager *)ctx;
    if (tm->active) {
        DirtyPage *dirty = find_dirty_page(tm, page_id);
        if (dirty != NULL) {
            memcpy(buffer, dirty->data, PAGE_SIZE);
            return 0;
        }
    }
    return pager_raw_read(tm->pager, page_id, buffer);
}

static int tx_write_hook(void *ctx, uint32_t page_id, const uint8_t buffer[PAGE_SIZE]) {
    TransactionManager *tm = (TransactionManager *)ctx;
    if (page_id >= tm->pager->page_count) {
        return -1;
    }
    if (tm->active) {
        return buffer_dirty_page(tm, page_id, buffer);
    }
    return pager_raw_write(tm->pager, page_id, buffer);
}

static int tx_alloc_hook(void *ctx, uint32_t *new_page_id) {
    TransactionManager *tm = (TransactionManager *)ctx;
    uint32_t page_id = tm->pager->page_count;
    uint8_t zero_page[PAGE_SIZE] = {0};

    if (tm->active) {
        if (buffer_dirty_page(tm, page_id, zero_page) != 0) {
            return -1;
        }
        tm->pager->page_count++;
        *new_page_id = page_id;
        return 0;
    }

    if (pager_raw_write(tm->pager, page_id, zero_page) != 0) {
        return -1;
    }
    *new_page_id = page_id;
    return 0;
}

/* --- Public Transaction API --- */

int tx_init(TransactionManager *tm, Pager *pager, const char *db_path, int *out_recovered_tx) {
    if (tm == NULL || pager == NULL || db_path == NULL) return -1;

    memset(tm, 0, sizeof(*tm));
    tm->pager = pager;
    tm->next_tx_id = 1;

    if (wal_open(&tm->wal, db_path) != 0) {
        return -1;
    }

    /* Recover any committed transactions left in the WAL from a previous run */
    if (wal_recover(&tm->wal, pager, out_recovered_tx) != 0) {
        wal_close(&tm->wal);
        return -1;
    }

    /* Attach hooks so all higher layers automatically route I/O through us */
    pager->hook_ctx = tm;
    pager->read_hook = tx_read_hook;
    pager->write_hook = tx_write_hook;
    pager->alloc_hook = tx_alloc_hook;
    return 0;
}

void tx_close(TransactionManager *tm) {
    if (tm == NULL) return;

    if (tm->active) {
        tx_rollback(tm);
    }

    if (tm->pager != NULL) {
        tm->pager->hook_ctx = NULL;
        tm->pager->read_hook = NULL;
        tm->pager->write_hook = NULL;
        tm->pager->alloc_hook = NULL;
    }

    free(tm->dirty_pages);
    tm->dirty_pages = NULL;
    tm->dirty_count = 0;
    tm->dirty_cap = 0;

    wal_close(&tm->wal);
}

int tx_begin(TransactionManager *tm) {
    if (tm == NULL || tm->active) return -1;

    tm->active = 1;
    tm->current_tx_id = tm->next_tx_id++;
    tm->saved_page_count = tm->pager->page_count;
    tm->dirty_count = 0;
    return 0;
}

int tx_commit(TransactionManager *tm) {
    if (tm == NULL || !tm->active) return -1;

    /* 1. Write-Ahead: log every dirty page to <db>-wal first */
    for (size_t i = 0; i < tm->dirty_count; i++) {
        if (wal_append_page(&tm->wal,
                            tm->current_tx_id,
                            tm->dirty_pages[i].page_id,
                            tm->dirty_pages[i].data) != 0) {
            return -1;
        }
    }

    /* 2. Write COMMIT marker and fsync WAL -> transaction is now durable! */
    if (wal_append_commit(&tm->wal, tm->current_tx_id, tm->pager->page_count) != 0) {
        return -1;
    }

    /* 3. Checkpoint: apply dirty pages to the main .db file and fsync it */
    for (size_t i = 0; i < tm->dirty_count; i++) {
        if (pager_raw_write(tm->pager,
                            tm->dirty_pages[i].page_id,
                            tm->dirty_pages[i].data) != 0) {
            return -1;
        }
    }
    if (pager_sync(tm->pager) != 0) {
        return -1;
    }

    /* 4. Checkpoint succeeded -> reset WAL back to an empty header */
    if (wal_reset(&tm->wal) != 0) {
        return -1;
    }

    tm->dirty_count = 0;
    tm->active = 0;
    return 0;
}

int tx_rollback(TransactionManager *tm) {
    if (tm == NULL || !tm->active) return -1;

    /* Main .db file was never touched: just drop dirty buffer & restore page_count */
    tm->pager->page_count = tm->saved_page_count;
    tm->dirty_count = 0;
    tm->active = 0;
    return 0;
}

int tx_simulate_crash_in_wal(TransactionManager *tm, int write_commit_marker) {
    if (tm == NULL || !tm->active) return -1;

    for (size_t i = 0; i < tm->dirty_count; i++) {
        if (wal_append_page(&tm->wal,
                            tm->current_tx_id,
                            tm->dirty_pages[i].page_id,
                            tm->dirty_pages[i].data) != 0) {
            return -1;
        }
    }

    if (write_commit_marker) {
        if (wal_append_commit(&tm->wal, tm->current_tx_id, tm->pager->page_count) != 0) {
            return -1;
        }
    } else {
        if (wal_sync(&tm->wal) != 0) {
            return -1;
        }
    }

    /* Abandon in-memory state WITHOUT writing to the main .db file */
    tm->pager->page_count = tm->saved_page_count;
    tm->dirty_count = 0;
    tm->active = 0;
    return 0;
}
