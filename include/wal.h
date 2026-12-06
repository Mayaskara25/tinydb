#ifndef WAL_H
#define WAL_H

#include "pager.h"
#include <stdint.h>

#define WAL_MAGIC          "WAL1"
#define WAL_VERSION        1
#define WAL_HEADER_SIZE    16
#define WAL_REC_HEADER_SIZE 16

/* Record types stored inside the <db>-wal file */
#define WAL_REC_PAGE       1  /* Followed by 4096-byte page image */
#define WAL_REC_COMMIT     2  /* Marks transaction `tx_id` as durably committed */

typedef struct {
    int fd;
    char path[256];
} Wal;

/* Open (or create) the WAL file at `<db_path>-wal` and validate/write its header. */
int wal_open(Wal *wal, const char *db_path);

/* Close the WAL file descriptor. */
void wal_close(Wal *wal);

/* Append a modified page image for transaction `tx_id` to the WAL. */
int wal_append_page(Wal *wal, uint32_t tx_id, uint32_t page_id, const uint8_t page[PAGE_SIZE]);

/* Append a COMMIT marker for transaction `tx_id` and fsync the WAL file. */
int wal_append_commit(Wal *wal, uint32_t tx_id, uint32_t final_page_count);

/* Flush WAL writes to disk via fsync. */
int wal_sync(Wal *wal);

/* Reset/truncate the WAL back to an empty valid header (after a checkpoint). */
int wal_reset(Wal *wal);

/*
 * Replay all committed transactions from `wal` into `pager`, ignoring any
 * uncommitted or partially written transactions.
 * Stores the number of recovered transactions in `out_recovered_tx` (if non-NULL).
 */
int wal_recover(Wal *wal, Pager *pager, int *out_recovered_tx);

#endif
