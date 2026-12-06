#include "table.h"
#include <string.h>

/*
 * On-disk layout of a Data Page (4096 bytes total):
 *
 *   Offset  Size  Field
 *   ------  ----  ----------------------------------------------
 *   0       4     Magic bytes: "DAT1"
 *   4       4     next_page (uint32_t LE; 0 means no next page)
 *   8       4     row_count (uint32_t LE; rows stored on this page)
 *   12      4     row_size  (uint32_t LE; bytes per encoded row)
 *   16      4080  Packed fixed-width rows: slot 0, slot 1, ...
 */

static void write_u32_le(uint8_t *dest, uint32_t value) {
    dest[0] = (uint8_t)(value & 0xFFu);
    dest[1] = (uint8_t)((value >> 8) & 0xFFu);
    dest[2] = (uint8_t)((value >> 16) & 0xFFu);
    dest[3] = (uint8_t)((value >> 24) & 0xFFu);
}

static uint32_t read_u32_le(const uint8_t *src) {
    return (uint32_t)src[0] |
           ((uint32_t)src[1] << 8) |
           ((uint32_t)src[2] << 16) |
           ((uint32_t)src[3] << 24);
}

static void init_empty_data_page(uint8_t page[PAGE_SIZE], uint32_t row_size) {
    memset(page, 0, PAGE_SIZE);
    memcpy(page, DATA_PAGE_MAGIC, 4);
    write_u32_le(page + 4, 0);        /* next_page = 0 */
    write_u32_le(page + 8, 0);        /* row_count = 0 */
    write_u32_le(page + 12, row_size);
}

Value value_int(int32_t num) {
    Value val;
    memset(&val, 0, sizeof(val));
    val.type = COL_INT;
    val.int_val = num;
    return val;
}

Value value_text(const char *str) {
    Value val;
    memset(&val, 0, sizeof(val));
    val.type = COL_TEXT;
    if (str != NULL) {
        strncpy(val.text_val, str, COL_TEXT_WIDTH - 1);
    }
    return val;
}

int row_encode(const TableSchema *schema, const Row *row, uint8_t *out_bytes) {
    if (schema == NULL || row == NULL || out_bytes == NULL) {
        return -1;
    }
    if (row->value_count != schema->column_count) {
        return -1;
    }

    uint32_t offset = 0;
    for (uint8_t i = 0; i < schema->column_count; i++) {
        const Column *col = &schema->columns[i];
        const Value *val = &row->values[i];

        if (val->type != col->type) {
            return -1;
        }

        if (col->type == COL_INT) {
            write_u32_le(out_bytes + offset, (uint32_t)val->int_val);
        } else if (col->type == COL_TEXT) {
            memset(out_bytes + offset, 0, COL_TEXT_WIDTH);
            strncpy((char *)(out_bytes + offset), val->text_val, COL_TEXT_WIDTH - 1);
        } else {
            return -1;
        }

        offset += col->width;
    }

    return 0;
}

int row_decode(const TableSchema *schema, const uint8_t *in_bytes, Row *out_row) {
    if (schema == NULL || in_bytes == NULL || out_row == NULL) {
        return -1;
    }

    memset(out_row, 0, sizeof(*out_row));
    out_row->value_count = schema->column_count;

    uint32_t offset = 0;
    for (uint8_t i = 0; i < schema->column_count; i++) {
        const Column *col = &schema->columns[i];
        Value *val = &out_row->values[i];
        val->type = col->type;

        if (col->type == COL_INT) {
            val->int_val = (int32_t)read_u32_le(in_bytes + offset);
        } else if (col->type == COL_TEXT) {
            memcpy(val->text_val, in_bytes + offset, COL_TEXT_WIDTH);
            val->text_val[COL_TEXT_WIDTH - 1] = '\0';
        } else {
            return -1;
        }

        offset += col->width;
    }

    return 0;
}

int data_page_read_header(const uint8_t page[PAGE_SIZE],
                          uint32_t *out_next_page,
                          uint32_t *out_row_count,
                          uint32_t *out_row_size) {
    if (page == NULL || memcmp(page, DATA_PAGE_MAGIC, 4) != 0) {
        return -1;
    }
    if (out_next_page != NULL) {
        *out_next_page = read_u32_le(page + 4);
    }
    if (out_row_count != NULL) {
        *out_row_count = read_u32_le(page + 8);
    }
    if (out_row_size != NULL) {
        *out_row_size = read_u32_le(page + 12);
    }
    return 0;
}

int table_insert_row(Pager *pager,
                     TableSchema *schema,
                     const Row *row,
                     RowLocation *out_loc) {
    if (pager == NULL || schema == NULL || row == NULL) {
        return -1;
    }

    uint32_t row_size = schema_row_size(schema);
    if (row_size == 0 || row_size > DATA_PAGE_PAYLOAD) {
        return -1;
    }

    /* Encode the row into a temporary buffer first so we fail cleanly on bad input */
    uint8_t encoded_row[DATA_PAGE_PAYLOAD];
    if (row_encode(schema, row, encoded_row) != 0) {
        return -1;
    }

    uint32_t max_rows_per_page = DATA_PAGE_PAYLOAD / row_size;
    uint32_t target_page_id = schema->last_data_page;
    uint8_t page[PAGE_SIZE];

    /* Case 1: Table has no data pages yet -> allocate its first data page */
    if (target_page_id == 0) {
        if (pager_alloc(pager, &target_page_id) != 0) {
            return -1;
        }
        init_empty_data_page(page, row_size);
        if (pager_write(pager, target_page_id, page) != 0) {
            return -1;
        }

        schema->first_data_page = target_page_id;
        schema->last_data_page = target_page_id;
        if (catalog_update(pager, schema) != CATALOG_OK) {
            return -1;
        }
    } else {
        if (pager_read(pager, target_page_id, page) != 0) {
            return -1;
        }
    }

    uint32_t next_page = 0;
    uint32_t row_count = 0;
    uint32_t stored_row_size = 0;
    if (data_page_read_header(page, &next_page, &row_count, &stored_row_size) != 0 ||
        stored_row_size != row_size) {
        return -1;
    }

    /* Case 2: Current last page is full -> allocate a new page and link it */
    if (row_count >= max_rows_per_page) {
        uint32_t new_page_id = 0;
        if (pager_alloc(pager, &new_page_id) != 0) {
            return -1;
        }

        /* Link the old last page to the newly allocated page */
        write_u32_le(page + 4, new_page_id);
        if (pager_write(pager, target_page_id, page) != 0) {
            return -1;
        }

        /* Initialize the new page and make it our target */
        target_page_id = new_page_id;
        init_empty_data_page(page, row_size);
        row_count = 0;

        schema->last_data_page = target_page_id;
        if (catalog_update(pager, schema) != CATALOG_OK) {
            return -1;
        }
    }

    /* Copy the encoded row into the next free slot and update row_count */
    uint32_t slot_index = row_count;
    uint32_t byte_offset = DATA_PAGE_HEADER_SIZE + slot_index * row_size;
    memcpy(page + byte_offset, encoded_row, row_size);
    write_u32_le(page + 8, row_count + 1);

    if (pager_write(pager, target_page_id, page) != 0) {
        return -1;
    }

    if (out_loc != NULL) {
        out_loc->page_id = target_page_id;
        out_loc->slot_index = slot_index;
    }
    return 0;
}

int table_read_row(Pager *pager,
                   const TableSchema *schema,
                   RowLocation loc,
                   Row *out_row) {
    if (pager == NULL || schema == NULL || out_row == NULL) {
        return -1;
    }

    uint8_t page[PAGE_SIZE];
    if (pager_read(pager, loc.page_id, page) != 0) {
        return -1;
    }

    uint32_t row_count = 0;
    uint32_t stored_row_size = 0;
    if (data_page_read_header(page, NULL, &row_count, &stored_row_size) != 0) {
        return -1;
    }

    uint32_t expected_row_size = schema_row_size(schema);
    if (stored_row_size != expected_row_size || loc.slot_index >= row_count) {
        return -1;
    }

    uint32_t byte_offset = DATA_PAGE_HEADER_SIZE + loc.slot_index * expected_row_size;
    return row_decode(schema, page + byte_offset, out_row);
}
