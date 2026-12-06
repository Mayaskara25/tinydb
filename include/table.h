#ifndef TABLE_H
#define TABLE_H

#include "pager.h"
#include "schema.h"
#include <stdint.h>

#define DATA_PAGE_MAGIC       "DAT1"
#define DATA_PAGE_HEADER_SIZE 16
#define DATA_PAGE_PAYLOAD     (PAGE_SIZE - DATA_PAGE_HEADER_SIZE)

/* Per-slot tombstone flag (byte 0 of every row slot on a data page) */
#define SLOT_DELETED          0
#define SLOT_ACTIVE           1

/* Table operation status codes */
#define TABLE_OK              0
#define TABLE_ERR            -1
#define TABLE_ERR_DELETED    -2

/* A single typed cell value inside a row */
typedef struct {
    uint8_t type; /* COL_INT or COL_TEXT */
    int32_t int_val;
    char text_val[COL_TEXT_WIDTH];
} Value;

/* A generic row matching any TableSchema */
typedef struct {
    uint8_t value_count;
    Value values[MAX_COLUMNS];
} Row;

/* Physical location of a stored row on disk (used by Table, Cursor, and B+ tree) */
typedef struct {
    uint32_t page_id;
    uint32_t slot_index;
} RowLocation;

/* Convenience helpers to construct Value structs cleanly */
Value value_int(int32_t num);
Value value_text(const char *str);

/* Total bytes per slot on a data page: 1 status byte + encoded row bytes. */
uint32_t table_slot_size(const TableSchema *schema);

/* Encode a generic Row into fixed-width little-endian bytes according to `schema`. */
int row_encode(const TableSchema *schema, const Row *row, uint8_t *out_bytes);

/* Decode fixed-width bytes back into a generic Row according to `schema`. */
int row_decode(const TableSchema *schema, const uint8_t *in_bytes, Row *out_row);

/* Read and validate the 16-byte header of a DAT1 data page. */
int data_page_read_header(const uint8_t page[PAGE_SIZE],
                          uint32_t *out_next_page,
                          uint32_t *out_row_count,
                          uint32_t *out_row_size);

/*
 * Append a row to the table's linked list of data pages.
 * Automatically allocates a new data page when the table is empty or the
 * current last page is full, and updates the catalog.
 * If `out_loc` is non-NULL, stores the (page_id, slot_index) of the inserted row.
 */
int table_insert_row(Pager *pager,
                     TableSchema *schema,
                     const Row *row,
                     RowLocation *out_loc);

/*
 * Read a single row directly from a known (page_id, slot_index).
 * Returns TABLE_OK (0), TABLE_ERR_DELETED (-2) if deleted, or TABLE_ERR (-1).
 */
int table_read_row(Pager *pager,
                   const TableSchema *schema,
                   RowLocation loc,
                   Row *out_row);

/*
 * Mark the row at `loc` as deleted using its 1-byte tombstone flag.
 * Does NOT shift other rows, so existing RowLocations remain valid.
 */
int table_delete_row(Pager *pager,
                     const TableSchema *schema,
                     RowLocation loc);

#endif
