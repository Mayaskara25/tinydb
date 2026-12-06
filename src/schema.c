#include "schema.h"
#include <string.h>

/*
 * On-disk layout of Page 1 (Catalog Page, 4096 bytes total):
 *
 *   Offset  Size  Field
 *   ------  ----  -------------------------------------------
 *   0       4     Magic bytes: "CAT1"
 *   4       4     table_count (uint32_t, little-endian)
 *   8       3996  12 fixed table slots, 333 bytes each
 *
 * Layout of each 333-byte table slot:
 *   0       32    table name (null-padded ASCII)
 *   32      1     column_count (1..8)
 *   33      4     first_data_page (uint32_t, little-endian)
 *   37      4     last_data_page  (uint32_t, little-endian)
 *   41      4     index_root_page (uint32_t, little-endian)
 *   45      288   8 column slots, 36 bytes each
 *
 * Layout of each 36-byte column slot:
 *   0       32    column name (null-padded ASCII)
 *   32      1     type (COL_INT=1, COL_TEXT=2)
 *   33      2     width (uint16_t, little-endian)
 *   35      1     primary_key (0 or 1)
 */

#define CATALOG_MAGIC       "CAT1"
#define CATALOG_HEADER_SIZE 8
#define COLUMN_SLOT_SIZE    36
#define TABLE_SLOT_HEADER   45
#define TABLE_SLOT_SIZE     (TABLE_SLOT_HEADER + MAX_COLUMNS * COLUMN_SLOT_SIZE) /* 333 bytes */

/* --- Little-endian byte helpers (never write raw structs to disk) --- */

static void write_u16_le(uint8_t *dest, uint16_t value) {
    dest[0] = (uint8_t)(value & 0xFFu);
    dest[1] = (uint8_t)((value >> 8) & 0xFFu);
}

static uint16_t read_u16_le(const uint8_t *src) {
    return (uint16_t)src[0] | ((uint16_t)src[1] << 8);
}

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

/* --- Validation helpers --- */

static int is_valid_name(const char name[SCHEMA_NAME_SIZE]) {
    /* Name must be non-empty and null-terminated within SCHEMA_NAME_SIZE bytes */
    size_t len = strnlen(name, SCHEMA_NAME_SIZE);
    return (len > 0 && len < SCHEMA_NAME_SIZE);
}

static int validate_schema(const TableSchema *schema) {
    if (schema == NULL) {
        return CATALOG_ERR;
    }
    if (!is_valid_name(schema->name)) {
        return CATALOG_ERR;
    }
    if (schema->column_count == 0 || schema->column_count > MAX_COLUMNS) {
        return CATALOG_ERR;
    }

    int primary_key_count = 0;

    for (uint8_t i = 0; i < schema->column_count; i++) {
        const Column *col = &schema->columns[i];

        if (!is_valid_name(col->name)) {
            return CATALOG_ERR;
        }
        if (col->primary_key != 0 && col->primary_key != 1) {
            return CATALOG_ERR;
        }

        if (col->type == COL_INT) {
            if (col->width != COL_INT_WIDTH) {
                return CATALOG_ERR;
            }
        } else if (col->type == COL_TEXT) {
            if (col->width != COL_TEXT_WIDTH) {
                return CATALOG_ERR;
            }
        } else {
            return CATALOG_ERR;
        }

        if (col->primary_key == 1) {
            if (col->type != COL_INT) {
                /* Primary keys must be INT in this version of TinyDB */
                return CATALOG_ERR;
            }
            primary_key_count++;
            if (primary_key_count > 1) {
                return CATALOG_ERR;
            }
        }

        /* Reject duplicate column names within the same table */
        for (uint8_t j = 0; j < i; j++) {
            if (strcmp(schema->columns[j].name, col->name) == 0) {
                return CATALOG_ERR;
            }
        }
    }

    return CATALOG_OK;
}

/* --- Serialization / Deserialization of one 333-byte table slot --- */

static void encode_table_slot(const TableSchema *schema, uint8_t slot[TABLE_SLOT_SIZE]) {
    memset(slot, 0, TABLE_SLOT_SIZE);

    strncpy((char *)slot, schema->name, SCHEMA_NAME_SIZE - 1);
    slot[32] = schema->column_count;
    write_u32_le(slot + 33, schema->first_data_page);
    write_u32_le(slot + 37, schema->last_data_page);
    write_u32_le(slot + 41, schema->index_root_page);

    for (uint8_t i = 0; i < schema->column_count; i++) {
        const Column *col = &schema->columns[i];
        uint8_t *col_slot = slot + TABLE_SLOT_HEADER + (size_t)i * COLUMN_SLOT_SIZE;

        strncpy((char *)col_slot, col->name, SCHEMA_NAME_SIZE - 1);
        col_slot[32] = col->type;
        write_u16_le(col_slot + 33, col->width);
        col_slot[35] = col->primary_key;
    }
}

static void decode_table_slot(const uint8_t slot[TABLE_SLOT_SIZE], TableSchema *out_schema) {
    memset(out_schema, 0, sizeof(*out_schema));

    memcpy(out_schema->name, slot, SCHEMA_NAME_SIZE);
    out_schema->name[SCHEMA_NAME_SIZE - 1] = '\0';

    out_schema->column_count = slot[32];
    out_schema->first_data_page = read_u32_le(slot + 33);
    out_schema->last_data_page = read_u32_le(slot + 37);
    out_schema->index_root_page = read_u32_le(slot + 41);

    uint8_t count = out_schema->column_count;
    if (count > MAX_COLUMNS) {
        count = MAX_COLUMNS;
    }

    for (uint8_t i = 0; i < count; i++) {
        Column *col = &out_schema->columns[i];
        const uint8_t *col_slot = slot + TABLE_SLOT_HEADER + (size_t)i * COLUMN_SLOT_SIZE;

        memcpy(col->name, col_slot, SCHEMA_NAME_SIZE);
        col->name[SCHEMA_NAME_SIZE - 1] = '\0';
        col->type = col_slot[32];
        col->width = read_u16_le(col_slot + 33);
        col->primary_key = col_slot[35];
    }
}

/* Read and validate the catalog page from disk into `page`. */
static int load_catalog_page(Pager *pager, uint8_t page[PAGE_SIZE], uint32_t *out_count) {
    if (pager == NULL || pager->page_count <= CATALOG_PAGE_ID) {
        return CATALOG_ERR;
    }
    if (pager_read(pager, CATALOG_PAGE_ID, page) != 0) {
        return CATALOG_ERR;
    }
    if (memcmp(page, CATALOG_MAGIC, 4) != 0) {
        return CATALOG_ERR;
    }

    uint32_t count = read_u32_le(page + 4);
    if (count > CATALOG_MAX_TABLES) {
        return CATALOG_ERR;
    }

    if (out_count != NULL) {
        *out_count = count;
    }
    return CATALOG_OK;
}

/* --- Public API --- */

int catalog_open(Pager *pager) {
    if (pager == NULL || pager->fd < 0) {
        return CATALOG_ERR;
    }

    /* Brand new DB only has header page 0; allocate page 1 for the catalog */
    if (pager->page_count == 1) {
        uint32_t allocated_page = 0;
        if (pager_alloc(pager, &allocated_page) != 0 || allocated_page != CATALOG_PAGE_ID) {
            return CATALOG_ERR;
        }

        uint8_t empty_catalog[PAGE_SIZE] = {0};
        memcpy(empty_catalog, CATALOG_MAGIC, 4);
        write_u32_le(empty_catalog + 4, 0);

        if (pager_write(pager, CATALOG_PAGE_ID, empty_catalog) != 0) {
            return CATALOG_ERR;
        }
        return CATALOG_OK;
    }

    /* Existing DB: verify page 1 has a valid catalog header */
    uint8_t page[PAGE_SIZE];
    return load_catalog_page(pager, page, NULL);
}

int catalog_count(Pager *pager, uint32_t *table_count) {
    if (table_count == NULL) {
        return CATALOG_ERR;
    }

    uint8_t page[PAGE_SIZE];
    return load_catalog_page(pager, page, table_count);
}

int catalog_get(Pager *pager, uint32_t index, TableSchema *out_schema) {
    if (out_schema == NULL) {
        return CATALOG_ERR;
    }

    uint8_t page[PAGE_SIZE];
    uint32_t count = 0;
    if (load_catalog_page(pager, page, &count) != CATALOG_OK) {
        return CATALOG_ERR;
    }
    if (index >= count) {
        return CATALOG_ERR_NOT_FOUND;
    }

    const uint8_t *slot = page + CATALOG_HEADER_SIZE + (size_t)index * TABLE_SLOT_SIZE;
    decode_table_slot(slot, out_schema);
    return CATALOG_OK;
}

int catalog_find(Pager *pager, const char *table_name, TableSchema *out_schema) {
    if (table_name == NULL || out_schema == NULL) {
        return CATALOG_ERR;
    }

    uint8_t page[PAGE_SIZE];
    uint32_t count = 0;
    if (load_catalog_page(pager, page, &count) != CATALOG_OK) {
        return CATALOG_ERR;
    }

    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *slot = page + CATALOG_HEADER_SIZE + (size_t)i * TABLE_SLOT_SIZE;
        TableSchema candidate;
        decode_table_slot(slot, &candidate);

        if (strcmp(candidate.name, table_name) == 0) {
            *out_schema = candidate;
            return CATALOG_OK;
        }
    }

    return CATALOG_ERR_NOT_FOUND;
}

int catalog_add(Pager *pager, const TableSchema *schema) {
    if (validate_schema(schema) != CATALOG_OK) {
        return CATALOG_ERR;
    }

    uint8_t page[PAGE_SIZE];
    uint32_t count = 0;
    if (load_catalog_page(pager, page, &count) != CATALOG_OK) {
        return CATALOG_ERR;
    }

    /* Check for duplicate table name */
    for (uint32_t i = 0; i < count; i++) {
        const uint8_t *slot = page + CATALOG_HEADER_SIZE + (size_t)i * TABLE_SLOT_SIZE;
        TableSchema existing;
        decode_table_slot(slot, &existing);

        if (strcmp(existing.name, schema->name) == 0) {
            return CATALOG_ERR_DUPLICATE;
        }
    }

    if (count >= CATALOG_MAX_TABLES) {
        return CATALOG_ERR_FULL;
    }

    uint8_t *dest_slot = page + CATALOG_HEADER_SIZE + (size_t)count * TABLE_SLOT_SIZE;
    encode_table_slot(schema, dest_slot);
    write_u32_le(page + 4, count + 1);

    if (pager_write(pager, CATALOG_PAGE_ID, page) != 0) {
        return CATALOG_ERR;
    }

    return CATALOG_OK;
}

int catalog_update(Pager *pager, const TableSchema *schema) {
    if (validate_schema(schema) != CATALOG_OK) {
        return CATALOG_ERR;
    }

    uint8_t page[PAGE_SIZE];
    uint32_t count = 0;
    if (load_catalog_page(pager, page, &count) != CATALOG_OK) {
        return CATALOG_ERR;
    }

    for (uint32_t i = 0; i < count; i++) {
        uint8_t *slot = page + CATALOG_HEADER_SIZE + (size_t)i * TABLE_SLOT_SIZE;
        TableSchema existing;
        decode_table_slot(slot, &existing);

        if (strcmp(existing.name, schema->name) == 0) {
            encode_table_slot(schema, slot);
            if (pager_write(pager, CATALOG_PAGE_ID, page) != 0) {
                return CATALOG_ERR;
            }
            return CATALOG_OK;
        }
    }

    return CATALOG_ERR_NOT_FOUND;
}

uint32_t schema_row_size(const TableSchema *schema) {
    if (schema == NULL) {
        return 0;
    }
    uint32_t total_bytes = 0;
    for (uint8_t i = 0; i < schema->column_count; i++) {
        total_bytes += schema->columns[i].width;
    }
    return total_bytes;
}

int schema_primary_key_index(const TableSchema *schema) {
    if (schema == NULL) {
        return -1;
    }
    for (uint8_t i = 0; i < schema->column_count; i++) {
        if (schema->columns[i].primary_key) {
            return (int)i;
        }
    }
    return -1;
}
