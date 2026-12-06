#ifndef SCHEMA_H
#define SCHEMA_H

#include "pager.h"
#include <stdint.h>

#define SCHEMA_NAME_SIZE   32
#define MAX_COLUMNS        8
#define CATALOG_PAGE_ID    1
#define CATALOG_MAX_TABLES 12

/* Supported column data types */
#define COL_INT            1
#define COL_TEXT           2

/* Fixed on-disk byte widths for each column type */
#define COL_INT_WIDTH      4
#define COL_TEXT_WIDTH     32

/* Catalog operation status codes */
#define CATALOG_OK            0
#define CATALOG_ERR          -1
#define CATALOG_ERR_DUPLICATE -2
#define CATALOG_ERR_FULL     -3
#define CATALOG_ERR_NOT_FOUND -4

/* Metadata for a single column inside a table */
typedef struct {
    char name[SCHEMA_NAME_SIZE];
    uint8_t type;        /* COL_INT or COL_TEXT */
    uint16_t width;      /* Byte width on disk (4 for INT, 32 for TEXT) */
    uint8_t primary_key; /* 1 if this column is the primary key, else 0 */
} Column;

/* Metadata for a single table stored in the catalog */
typedef struct {
    char name[SCHEMA_NAME_SIZE];
    uint8_t column_count;
    uint32_t first_data_page; /* 0 until the table has its first data page */
    uint32_t last_data_page;  /* 0 until the table has its first data page */
    uint32_t index_root_page; /* 0 until the table has a B+ tree index */
    Column columns[MAX_COLUMNS];
} TableSchema;

/*
 * Ensure page 1 is a valid catalog page.
 * If the database is brand new (only page 0 exists), allocates page 1
 * and writes an empty catalog header ("CAT1", table_count = 0).
 * If page 1 already exists, validates its "CAT1" magic bytes.
 */
int catalog_open(Pager *pager);

/* Read the number of tables currently stored in the catalog. */
int catalog_count(Pager *pager, uint32_t *table_count);

/* Load the table schema at slot `index` (0 <= index < table_count). */
int catalog_get(Pager *pager, uint32_t index, TableSchema *out_schema);

/* Find a table by exact name. Returns CATALOG_OK or CATALOG_ERR_NOT_FOUND. */
int catalog_find(Pager *pager, const char *table_name, TableSchema *out_schema);

/*
 * Add a new table schema to the catalog.
 * Returns:
 *   CATALOG_OK (0)             on success
 *   CATALOG_ERR_DUPLICATE (-2) if a table with the same name already exists
 *   CATALOG_ERR_FULL (-3)      if all 12 catalog slots are used
 *   CATALOG_ERR (-1)           on invalid schema or I/O error
 */
int catalog_add(Pager *pager, const TableSchema *schema);

/*
 * Update an existing table's metadata in place (matched by schema->name).
 * Used by higher layers to persist first_data_page, last_data_page, and
 * index_root_page as rows and indexes are created.
 */
int catalog_update(Pager *pager, const TableSchema *schema);

/* Return total encoded byte width of one row for this table schema. */
uint32_t schema_row_size(const TableSchema *schema);

/* Return the index of the primary key column, or -1 if the table has none. */
int schema_primary_key_index(const TableSchema *schema);

#endif
