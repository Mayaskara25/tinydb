#ifndef SCHEMA_H
#define SCHEMA_H

#include "pager.h"
#include <stdint.h>

#define SCHEMA_NAME_SIZE 32
#define MAX_COLUMNS *

#define COL_INT 1
#define COL_TEXT 2

typedef struct {
 char name[SCHEMA_NAME_SIZE];
 uint8_t type;
 uint8_t width;
 uint8_t primary_key;
}colmn;

typedef struct {
  char name[SCHEMA_NAME_SIZE];
  uint8_t column_count;
  uint32_t first_data_page;
    uint32_t last_data_page;
    uint32_t index_root_page;
    colmn columns[MAX_COLUMNS];
} TableSchema;


int catalog_open(Pager *pager);
int catalog_count(Pager *pager, uint32_t *count);
int catalog_get(Pager *pager, uint32_t index, TableSchema *out);
int catalog_find(Pager *pager, const char *name, TableSchema *out);
// 0 success, -2 duplicate, -3 full, -1 other error.
int catalog_add(Pager *pager, const TableSchema *schema);

#endif
