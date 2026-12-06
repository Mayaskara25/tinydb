#ifndef PARSER_H
#define PARSER_H

#include "pager.h"
#include "schema.h"
#include "table.h"
#include <stddef.h>
#include <stdio.h>

/* Supported SQL statement kinds */
typedef enum {
    STMT_CREATE_TABLE = 1,
    STMT_INSERT,
    STMT_SELECT,
    STMT_DELETE,
    STMT_BEGIN,
    STMT_COMMIT,
    STMT_ROLLBACK
} StatementType;

/* Optional EXPLAIN prefix parsed before a statement (used by M6 VM) */
typedef enum {
    EXPLAIN_NONE = 0,
    EXPLAIN_BYTECODE,   /* EXPLAIN <sql> */
    EXPLAIN_QUERY_PLAN  /* EXPLAIN QUERY PLAN <sql> */
} ExplainMode;

/* Parsed representation (AST) of one SQL statement */
typedef struct {
    StatementType type;
    ExplainMode explain_mode;

    char table_name[SCHEMA_NAME_SIZE];

    /* Used by CREATE TABLE */
    TableSchema create_schema;

    /* Used by INSERT INTO */
    Row insert_row;

    /* Used by SELECT ... WHERE col = val and DELETE ... WHERE col = val */
    int has_where;
    char where_column[SCHEMA_NAME_SIZE];
    Value where_value;
} Statement;

/*
 * Parse a single SQL string into `out_stmt`.
 * Supported syntax:
 *   CREATE TABLE t (col INT [PRIMARY KEY], col2 TEXT, ...);
 *   INSERT INTO t VALUES (1, 'hello', ...);
 *   SELECT * FROM t [WHERE col = val];
 *   DELETE FROM t [WHERE col = val];
 *   BEGIN; | COMMIT; | ROLLBACK;
 *   Optional prefix: EXPLAIN | EXPLAIN QUERY PLAN
 *
 * Returns 0 on success, -1 on syntax error (writing a message to `err_buf` if non-NULL).
 */
int sql_parse(const char *sql, Statement *out_stmt, char *err_buf, size_t err_size);

/*
 * Execute a parsed SQL statement directly against Pager / Catalog / Table / Cursor / B+ tree.
 * Prints human-readable output to `out` (if non-NULL).
 * Stores rows returned/deleted/inserted in `out_row_count` (if non-NULL).
 * Returns 0 on success, -1 on error.
 */
int sql_execute_direct(Pager *pager,
                       const Statement *stmt,
                       FILE *out,
                       int *out_row_count);

/* Helper to print one generic row as "val1 | val2 | ..." */
void print_row(FILE *out, const TableSchema *schema, const Row *row);

#endif
