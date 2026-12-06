#ifndef CURSOR_H
#define CURSOR_H

#include "pager.h"
#include "schema.h"
#include "table.h"
#include <stdint.h>

/*
 * Cursor walks sequentially through every active (non-deleted) row of a table,
 * following the linked list of DAT1 data pages (`next_page`).
 */
typedef struct {
    Pager *pager;
    TableSchema schema;
    uint32_t current_page_id;
    uint32_t current_slot;
    uint32_t page_next_id;
    uint32_t page_row_count;
    uint8_t page_buf[PAGE_SIZE]; /* Cached copy of current_page_id */
    int at_end;                  /* 1 if no active rows remain, 0 otherwise */
} Cursor;

/* Open a cursor at the first active row of `schema` (or at_end=1 if empty). */
int cursor_open(Cursor *cursor, Pager *pager, const TableSchema *schema);

/* Return 1 if the cursor has no more rows to read, 0 otherwise. */
int cursor_at_end(const Cursor *cursor);

/*
 * Decode the row currently pointed to by `cursor`.
 * If `out_loc` is non-NULL, also stores the row's (page_id, slot_index).
 */
int cursor_read(const Cursor *cursor, Row *out_row, RowLocation *out_loc);

/* Advance the cursor to the next active row (skipping deleted slots & crossing pages). */
int cursor_next(Cursor *cursor);

#endif
