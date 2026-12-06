#include "btree.h"
#include "cursor.h"
#include "parser.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* --- Minimal Lexer --- */

typedef enum {
    TOK_EOF = 0,
    TOK_IDENT,
    TOK_INT,
    TOK_STRING,
    TOK_LPAREN,
    TOK_RPAREN,
    TOK_COMMA,
    TOK_STAR,
    TOK_EQUALS,
    TOK_SEMICOLON
} TokenType;

typedef struct {
    TokenType type;
    char text[COL_TEXT_WIDTH];
    int32_t int_val;
} Token;

#define MAX_TOKENS 128

static void set_error(char *err_buf, size_t err_size, const char *msg) {
    if (err_buf != NULL && err_size > 0) {
        snprintf(err_buf, err_size, "%s", msg);
    }
}

/* Case-insensitive ASCII string comparison (for SQL keywords) */
static int str_eq_nocase(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0');
}

static int tokenize(const char *sql, Token tokens[MAX_TOKENS], int *out_count,
                    char *err_buf, size_t err_size) {
    int count = 0;
    const char *p = sql;

    while (*p != '\0') {
        /* Skip whitespace */
        while (isspace((unsigned char)*p)) {
            p++;
        }
        if (*p == '\0') {
            break;
        }
        if (count >= MAX_TOKENS - 1) {
            set_error(err_buf, err_size, "SQL statement too long (too many tokens)");
            return -1;
        }

        Token tok;
        memset(&tok, 0, sizeof(tok));

        if (*p == '(') { tok.type = TOK_LPAREN; p++; }
        else if (*p == ')') { tok.type = TOK_RPAREN; p++; }
        else if (*p == ',') { tok.type = TOK_COMMA; p++; }
        else if (*p == '*') { tok.type = TOK_STAR; p++; }
        else if (*p == '=') { tok.type = TOK_EQUALS; p++; }
        else if (*p == ';') { tok.type = TOK_SEMICOLON; p++; }
        else if (*p == '\'') {
            /* Single-quoted string literal */
            p++;
            size_t len = 0;
            while (*p != '\0' && *p != '\'') {
                if (len < COL_TEXT_WIDTH - 1) {
                    tok.text[len++] = *p;
                }
                p++;
            }
            if (*p != '\'') {
                set_error(err_buf, err_size, "Unterminated string literal");
                return -1;
            }
            p++; /* consume closing quote */
            tok.type = TOK_STRING;
            tok.text[len] = '\0';
        } else if (isdigit((unsigned char)*p) ||
                   (*p == '-' && isdigit((unsigned char)p[1]))) {
            /* Integer literal (supports negative numbers) */
            char *end = NULL;
            long val = strtol(p, &end, 10);
            tok.type = TOK_INT;
            tok.int_val = (int32_t)val;
            p = end;
        } else if (isalpha((unsigned char)*p) || *p == '_') {
            /* Keyword or identifier */
            size_t len = 0;
            while (isalnum((unsigned char)*p) || *p == '_') {
                if (len < SCHEMA_NAME_SIZE - 1) {
                    tok.text[len++] = *p;
                }
                p++;
            }
            tok.type = TOK_IDENT;
            tok.text[len] = '\0';
        } else {
            set_error(err_buf, err_size, "Unexpected character in SQL input");
            return -1;
        }

        tokens[count++] = tok;
    }

    tokens[count].type = TOK_EOF;
    *out_count = count;
    return 0;
}

/* --- Recursive-Descent Parser Helpers --- */

typedef struct {
    Token *tokens;
    int pos;
    int count;
    char *err_buf;
    size_t err_size;
} ParserState;

static const Token *peek(const ParserState *ps) {
    return &ps->tokens[ps->pos];
}

static const Token *advance(ParserState *ps) {
    if (ps->pos < ps->count) {
        return &ps->tokens[ps->pos++];
    }
    return &ps->tokens[ps->count];
}

static int match_keyword(ParserState *ps, const char *keyword) {
    const Token *t = peek(ps);
    if (t->type == TOK_IDENT && str_eq_nocase(t->text, keyword)) {
        advance(ps);
        return 1;
    }
    return 0;
}

static int expect_keyword(ParserState *ps, const char *keyword) {
    if (!match_keyword(ps, keyword)) {
        set_error(ps->err_buf, ps->err_size, "Unexpected keyword in SQL statement");
        return -1;
    }
    return 0;
}

static int expect_token(ParserState *ps, TokenType type, const char *err_msg) {
    if (peek(ps)->type != type) {
        set_error(ps->err_buf, ps->err_size, err_msg);
        return -1;
    }
    advance(ps);
    return 0;
}

static int parse_value(ParserState *ps, Value *out_val) {
    const Token *t = peek(ps);
    if (t->type == TOK_INT) {
        *out_val = value_int(t->int_val);
        advance(ps);
        return 0;
    }
    if (t->type == TOK_STRING) {
        *out_val = value_text(t->text);
        advance(ps);
        return 0;
    }
    set_error(ps->err_buf, ps->err_size, "Expected an integer or 'string' value");
    return -1;
}

static int parse_where_clause(ParserState *ps, Statement *stmt) {
    if (!match_keyword(ps, "WHERE")) {
        stmt->has_where = 0;
        return 0;
    }
    stmt->has_where = 1;

    if (peek(ps)->type != TOK_IDENT) {
        set_error(ps->err_buf, ps->err_size, "Expected column name after WHERE");
        return -1;
    }
    strncpy(stmt->where_column, advance(ps)->text, SCHEMA_NAME_SIZE - 1);

    if (expect_token(ps, TOK_EQUALS, "Expected '=' in WHERE clause") != 0) {
        return -1;
    }
    return parse_value(ps, &stmt->where_value);
}

static int parse_create_table(ParserState *ps, Statement *stmt) {
    if (expect_keyword(ps, "TABLE") != 0) return -1;

    if (peek(ps)->type != TOK_IDENT) {
        set_error(ps->err_buf, ps->err_size, "Expected table name after CREATE TABLE");
        return -1;
    }
    const char *table_name = advance(ps)->text;
    strncpy(stmt->table_name, table_name, SCHEMA_NAME_SIZE - 1);
    strncpy(stmt->create_schema.name, table_name, SCHEMA_NAME_SIZE - 1);

    if (expect_token(ps, TOK_LPAREN, "Expected '(' after table name") != 0) return -1;

    uint8_t col_count = 0;
    while (1) {
        if (col_count >= MAX_COLUMNS) {
            set_error(ps->err_buf, ps->err_size, "Too many columns (max 8)");
            return -1;
        }
        if (peek(ps)->type != TOK_IDENT) {
            set_error(ps->err_buf, ps->err_size, "Expected column name");
            return -1;
        }

        Column col;
        memset(&col, 0, sizeof(col));
        strncpy(col.name, advance(ps)->text, SCHEMA_NAME_SIZE - 1);

        if (match_keyword(ps, "INT")) {
            col.type = COL_INT;
            col.width = COL_INT_WIDTH;
        } else if (match_keyword(ps, "TEXT")) {
            col.type = COL_TEXT;
            col.width = COL_TEXT_WIDTH;
        } else {
            set_error(ps->err_buf, ps->err_size, "Column type must be INT or TEXT");
            return -1;
        }

        if (match_keyword(ps, "PRIMARY")) {
            if (expect_keyword(ps, "KEY") != 0) return -1;
            col.primary_key = 1;
        }

        stmt->create_schema.columns[col_count++] = col;

        if (peek(ps)->type == TOK_COMMA) {
            advance(ps);
            continue;
        }
        break;
    }

    if (expect_token(ps, TOK_RPAREN, "Expected ')' after column definitions") != 0) return -1;

    stmt->create_schema.column_count = col_count;
    stmt->type = STMT_CREATE_TABLE;
    return 0;
}

static int parse_insert(ParserState *ps, Statement *stmt) {
    if (expect_keyword(ps, "INTO") != 0) return -1;

    if (peek(ps)->type != TOK_IDENT) {
        set_error(ps->err_buf, ps->err_size, "Expected table name after INSERT INTO");
        return -1;
    }
    strncpy(stmt->table_name, advance(ps)->text, SCHEMA_NAME_SIZE - 1);

    if (expect_keyword(ps, "VALUES") != 0) return -1;
    if (expect_token(ps, TOK_LPAREN, "Expected '(' after VALUES") != 0) return -1;

    uint8_t val_count = 0;
    while (1) {
        if (val_count >= MAX_COLUMNS) {
            set_error(ps->err_buf, ps->err_size, "Too many values in INSERT");
            return -1;
        }
        if (parse_value(ps, &stmt->insert_row.values[val_count]) != 0) {
            return -1;
        }
        val_count++;

        if (peek(ps)->type == TOK_COMMA) {
            advance(ps);
            continue;
        }
        break;
    }

    if (expect_token(ps, TOK_RPAREN, "Expected ')' after VALUES list") != 0) return -1;

    stmt->insert_row.value_count = val_count;
    stmt->type = STMT_INSERT;
    return 0;
}

static int parse_select(ParserState *ps, Statement *stmt) {
    if (expect_token(ps, TOK_STAR, "Only SELECT * is supported") != 0) return -1;
    if (expect_keyword(ps, "FROM") != 0) return -1;

    if (peek(ps)->type != TOK_IDENT) {
        set_error(ps->err_buf, ps->err_size, "Expected table name after FROM");
        return -1;
    }
    strncpy(stmt->table_name, advance(ps)->text, SCHEMA_NAME_SIZE - 1);

    if (parse_where_clause(ps, stmt) != 0) return -1;

    stmt->type = STMT_SELECT;
    return 0;
}

static int parse_delete(ParserState *ps, Statement *stmt) {
    if (expect_keyword(ps, "FROM") != 0) return -1;

    if (peek(ps)->type != TOK_IDENT) {
        set_error(ps->err_buf, ps->err_size, "Expected table name after DELETE FROM");
        return -1;
    }
    strncpy(stmt->table_name, advance(ps)->text, SCHEMA_NAME_SIZE - 1);

    if (parse_where_clause(ps, stmt) != 0) return -1;

    stmt->type = STMT_DELETE;
    return 0;
}

int sql_parse(const char *sql, Statement *out_stmt, char *err_buf, size_t err_size) {
    if (sql == NULL || out_stmt == NULL) {
        set_error(err_buf, err_size, "Invalid arguments to sql_parse");
        return -1;
    }

    memset(out_stmt, 0, sizeof(*out_stmt));
    if (err_buf != NULL && err_size > 0) {
        err_buf[0] = '\0';
    }

    Token tokens[MAX_TOKENS];
    int token_count = 0;
    if (tokenize(sql, tokens, &token_count, err_buf, err_size) != 0) {
        return -1;
    }
    if (token_count == 0) {
        set_error(err_buf, err_size, "Empty SQL statement");
        return -1;
    }

    ParserState ps = { tokens, 0, token_count, err_buf, err_size };

    /* Optional EXPLAIN / EXPLAIN QUERY PLAN prefix */
    if (match_keyword(&ps, "EXPLAIN")) {
        if (match_keyword(&ps, "QUERY")) {
            if (expect_keyword(&ps, "PLAN") != 0) return -1;
            out_stmt->explain_mode = EXPLAIN_QUERY_PLAN;
        } else {
            out_stmt->explain_mode = EXPLAIN_BYTECODE;
        }
    }

    int rc = -1;
    if (match_keyword(&ps, "CREATE")) {
        rc = parse_create_table(&ps, out_stmt);
    } else if (match_keyword(&ps, "INSERT")) {
        rc = parse_insert(&ps, out_stmt);
    } else if (match_keyword(&ps, "SELECT")) {
        rc = parse_select(&ps, out_stmt);
    } else if (match_keyword(&ps, "DELETE")) {
        rc = parse_delete(&ps, out_stmt);
    } else if (match_keyword(&ps, "BEGIN")) {
        out_stmt->type = STMT_BEGIN;
        rc = 0;
    } else if (match_keyword(&ps, "COMMIT")) {
        out_stmt->type = STMT_COMMIT;
        rc = 0;
    } else if (match_keyword(&ps, "ROLLBACK")) {
        out_stmt->type = STMT_ROLLBACK;
        rc = 0;
    } else {
        set_error(err_buf, err_size, "Unknown SQL command");
        return -1;
    }

    if (rc != 0) {
        return -1;
    }

    /* Consume optional trailing semicolon and ensure no stray tokens remain */
    if (peek(&ps)->type == TOK_SEMICOLON) {
        advance(&ps);
    }
    if (peek(&ps)->type != TOK_EOF) {
        set_error(err_buf, err_size, "Unexpected trailing tokens in SQL statement");
        return -1;
    }

    return 0;
}

/* --- Direct Executor Helpers --- */

static int find_column_index(const TableSchema *schema, const char *col_name) {
    for (uint8_t i = 0; i < schema->column_count; i++) {
        if (strcmp(schema->columns[i].name, col_name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int value_equals(const Value *a, const Value *b) {
    if (a->type != b->type) {
        return 0;
    }
    if (a->type == COL_INT) {
        return a->int_val == b->int_val;
    }
    return strcmp(a->text_val, b->text_val) == 0;
}

void print_row(FILE *out, const TableSchema *schema, const Row *row) {
    if (out == NULL || schema == NULL || row == NULL) {
        return;
    }
    for (uint8_t i = 0; i < row->value_count; i++) {
        if (i > 0) {
            fprintf(out, " | ");
        }
        if (row->values[i].type == COL_INT) {
            fprintf(out, "%d", row->values[i].int_val);
        } else {
            fprintf(out, "%s", row->values[i].text_val);
        }
    }
    fprintf(out, "\n");
}

int sql_execute_direct(Pager *pager,
                       const Statement *stmt,
                       FILE *out,
                       int *out_row_count) {
    if (pager == NULL || stmt == NULL) {
        return -1;
    }
    if (out_row_count != NULL) {
        *out_row_count = 0;
    }

    if (stmt->type == STMT_CREATE_TABLE) {
        int rc = catalog_add(pager, &stmt->create_schema);
        if (rc != CATALOG_OK) {
            if (out != NULL) {
                fprintf(out, "Error: could not create table '%s' (code %d)\n",
                        stmt->table_name, rc);
            }
            return -1;
        }
        if (out != NULL) {
            fprintf(out, "Table '%s' created.\n", stmt->table_name);
        }
        return 0;
    }

    if (stmt->type == STMT_INSERT) {
        TableSchema schema;
        if (catalog_find(pager, stmt->table_name, &schema) != CATALOG_OK) {
            if (out != NULL) {
                fprintf(out, "Error: table '%s' not found.\n", stmt->table_name);
            }
            return -1;
        }

        /* If the table has a PRIMARY KEY, check for duplicate key before inserting */
        int pk_idx = schema_primary_key_index(&schema);
        int32_t pk_key = 0;
        if (pk_idx >= 0) {
            if ((uint8_t)pk_idx >= stmt->insert_row.value_count ||
                stmt->insert_row.values[pk_idx].type != COL_INT) {
                return -1;
            }
            pk_key = stmt->insert_row.values[pk_idx].int_val;
            RowLocation existing_loc;
            if (btree_search(pager, schema.index_root_page, pk_key, &existing_loc) == BTREE_OK) {
                if (out != NULL) {
                    fprintf(out, "Error: duplicate primary key %d.\n", pk_key);
                }
                return -1;
            }
        }

        RowLocation loc;
        if (table_insert_row(pager, &schema, &stmt->insert_row, &loc) != TABLE_OK) {
            if (out != NULL) {
                fprintf(out, "Error: row values do not match schema for '%s'.\n",
                        stmt->table_name);
            }
            return -1;
        }

        if (pk_idx >= 0) {
            uint32_t old_root = schema.index_root_page;
            if (btree_insert(pager, &schema.index_root_page, pk_key, loc) != BTREE_OK) {
                return -1;
            }
            if (schema.index_root_page != old_root) {
                if (catalog_update(pager, &schema) != CATALOG_OK) {
                    return -1;
                }
            }
        }

        if (out_row_count != NULL) {
            *out_row_count = 1;
        }
        return 0;
    }

    if (stmt->type == STMT_SELECT) {
        TableSchema schema;
        if (catalog_find(pager, stmt->table_name, &schema) != CATALOG_OK) {
            if (out != NULL) {
                fprintf(out, "Error: table '%s' not found.\n", stmt->table_name);
            }
            return -1;
        }

        int where_idx = -1;
        if (stmt->has_where) {
            where_idx = find_column_index(&schema, stmt->where_column);
            if (where_idx < 0 || schema.columns[where_idx].type != stmt->where_value.type) {
                if (out != NULL) {
                    fprintf(out, "Error: invalid WHERE column or type.\n");
                }
                return -1;
            }
        }

        int pk_idx = schema_primary_key_index(&schema);
        int matched = 0;

        /* Fast path: WHERE <primary_key> = <int> uses the B+ tree index */
        if (stmt->has_where && where_idx == pk_idx && pk_idx >= 0) {
            RowLocation loc;
            if (btree_search(pager, schema.index_root_page,
                             stmt->where_value.int_val, &loc) == BTREE_OK) {
                Row row;
                if (table_read_row(pager, &schema, loc, &row) == TABLE_OK) {
                    print_row(out, &schema, &row);
                    matched = 1;
                }
            }
        } else {
            /* General path: full table scan using Cursor */
            Cursor cursor;
            if (cursor_open(&cursor, pager, &schema) != 0) {
                return -1;
            }
            while (!cursor_at_end(&cursor)) {
                Row row;
                if (cursor_read(&cursor, &row, NULL) != 0) {
                    return -1;
                }
                if (!stmt->has_where ||
                    value_equals(&row.values[where_idx], &stmt->where_value)) {
                    print_row(out, &schema, &row);
                    matched++;
                }
                if (cursor_next(&cursor) != 0) {
                    return -1;
                }
            }
        }

        if (out_row_count != NULL) {
            *out_row_count = matched;
        }
        return 0;
    }

    if (stmt->type == STMT_DELETE) {
        TableSchema schema;
        if (catalog_find(pager, stmt->table_name, &schema) != CATALOG_OK) {
            if (out != NULL) {
                fprintf(out, "Error: table '%s' not found.\n", stmt->table_name);
            }
            return -1;
        }

        int where_idx = -1;
        if (stmt->has_where) {
            where_idx = find_column_index(&schema, stmt->where_column);
            if (where_idx < 0 || schema.columns[where_idx].type != stmt->where_value.type) {
                return -1;
            }
        }

        int pk_idx = schema_primary_key_index(&schema);
        int deleted = 0;

        /* Fast path: DELETE ... WHERE <primary_key> = <int> uses the B+ tree */
        if (stmt->has_where && where_idx == pk_idx && pk_idx >= 0) {
            RowLocation loc;
            if (btree_search(pager, schema.index_root_page,
                             stmt->where_value.int_val, &loc) == BTREE_OK) {
                if (table_delete_row(pager, &schema, loc) == TABLE_OK) {
                    btree_delete(pager, schema.index_root_page, stmt->where_value.int_val);
                    deleted = 1;
                }
            }
        } else {
            /* General path: scan with Cursor and tombstone matching rows */
            Cursor cursor;
            if (cursor_open(&cursor, pager, &schema) != 0) {
                return -1;
            }
            while (!cursor_at_end(&cursor)) {
                Row row;
                RowLocation loc;
                if (cursor_read(&cursor, &row, &loc) != 0) {
                    return -1;
                }
                if (!stmt->has_where ||
                    value_equals(&row.values[where_idx], &stmt->where_value)) {
                    if (table_delete_row(pager, &schema, loc) == TABLE_OK) {
                        if (pk_idx >= 0) {
                            btree_delete(pager, schema.index_root_page,
                                         row.values[pk_idx].int_val);
                        }
                        deleted++;
                    }
                }
                if (cursor_next(&cursor) != 0) {
                    return -1;
                }
            }
        }

        if (out_row_count != NULL) {
            *out_row_count = deleted;
        }
        return 0;
    }

    return -1;
}
