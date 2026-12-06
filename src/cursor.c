#include "cursor.h"
#include <string.h>

/* Load `page_id` into the cursor's page buffer and validate its DAT1 header. */
static int cursor_load_page(Cursor *cursor, uint32_t page_id) {
    if (pager_read(cursor->pager, page_id, cursor->page_buf) != 0) {
        return -1;
    }

    uint32_t stored_row_size = 0;
    if (data_page_read_header(cursor->page_buf,
                              &cursor->page_next_id,
                              &cursor->page_row_count,
                              &stored_row_size) != TABLE_OK) {
        return -1;
    }

    if (stored_row_size != schema_row_size(&cursor->schema)) {
        return -1;
    }

    cursor->current_page_id = page_id;
    cursor->current_slot = 0;
    return 0;
}

/*
 * Starting from (current_page_id, current_slot), move forward until an
 * active (non-deleted) slot is found, or mark the cursor as `at_end = 1`.
 */
static int cursor_skip_to_active(Cursor *cursor) {
    uint32_t slot_size = table_slot_size(&cursor->schema);

    while (1) {
        while (cursor->current_slot < cursor->page_row_count) {
            uint32_t offset = DATA_PAGE_HEADER_SIZE + cursor->current_slot * slot_size;
            if (cursor->page_buf[offset] == SLOT_ACTIVE) {
                cursor->at_end = 0;
                return 0;
            }
            cursor->current_slot++;
        }

        /* Finished this page; follow next_page link if one exists */
        if (cursor->page_next_id == 0) {
            cursor->at_end = 1;
            return 0;
        }

        if (cursor_load_page(cursor, cursor->page_next_id) != 0) {
            cursor->at_end = 1;
            return -1;
        }
    }
}

int cursor_open(Cursor *cursor, Pager *pager, const TableSchema *schema) {
    if (cursor == NULL || pager == NULL || schema == NULL) {
        return -1;
    }

    memset(cursor, 0, sizeof(*cursor));
    cursor->pager = pager;
    cursor->schema = *schema;

    /* Empty table: no data pages allocated yet */
    if (schema->first_data_page == 0) {
        cursor->at_end = 1;
        return 0;
    }

    if (cursor_load_page(cursor, schema->first_data_page) != 0) {
        cursor->at_end = 1;
        return -1;
    }

    return cursor_skip_to_active(cursor);
}

int cursor_at_end(const Cursor *cursor) {
    if (cursor == NULL) {
        return 1;
    }
    return cursor->at_end;
}

int cursor_read(const Cursor *cursor, Row *out_row, RowLocation *out_loc) {
    if (cursor == NULL || out_row == NULL || cursor->at_end) {
        return -1;
    }

    uint32_t slot_size = table_slot_size(&cursor->schema);
    uint32_t offset = DATA_PAGE_HEADER_SIZE + cursor->current_slot * slot_size;

    if (cursor->page_buf[offset] != SLOT_ACTIVE) {
        return -1;
    }

    if (row_decode(&cursor->schema, cursor->page_buf + offset + 1, out_row) != TABLE_OK) {
        return -1;
    }

    if (out_loc != NULL) {
        out_loc->page_id = cursor->current_page_id;
        out_loc->slot_index = cursor->current_slot;
    }
    return 0;
}

int cursor_next(Cursor *cursor) {
    if (cursor == NULL || cursor->at_end) {
        return 0;
    }

    cursor->current_slot++;
    return cursor_skip_to_active(cursor);
}
