#include "btree.h"
#include "cursor.h"
#include "vm.h"
#include <string.h>

static void set_err(char *err_buf, size_t err_size, const char *msg) {
    if (err_buf != NULL && err_size > 0) {
        snprintf(err_buf, err_size, "%s", msg);
    }
}

static const char *opcode_name(OpCode op) {
    switch (op) {
        case OP_HALT:           return "HALT";
        case OP_CREATE_TABLE:   return "CREATE_TABLE";
        case OP_OPEN_TABLE:     return "OPEN_TABLE";
        case OP_INSERT_ROW:     return "INSERT_ROW";
        case OP_INDEX_SEEK:     return "INDEX_SEEK";
        case OP_READ_BY_LOC:    return "READ_BY_LOC";
        case OP_CURSOR_OPEN:    return "CURSOR_OPEN";
        case OP_CURSOR_READ:    return "CURSOR_READ";
        case OP_FILTER_EQ:      return "FILTER_EQ";
        case OP_EMIT_ROW:       return "EMIT_ROW";
        case OP_DELETE_CURRENT: return "DELETE_CURRENT";
        case OP_CURSOR_NEXT:    return "CURSOR_NEXT";
        case OP_BEGIN_TX:       return "BEGIN_TX";
        case OP_COMMIT_TX:      return "COMMIT_TX";
        case OP_ROLLBACK_TX:    return "ROLLBACK_TX";
    }
    return "UNKNOWN";
}

static int emit(VmProgram *prog, OpCode op, int32_t p1, int32_t p2, const char *comment) {
    if (prog->length >= VM_MAX_INSTRUCTIONS) {
        return -1;
    }
    Instruction *ins = &prog->code[prog->length];
    ins->opcode = op;
    ins->p1 = p1;
    ins->p2 = p2;
    if (comment != NULL) {
        snprintf(ins->comment, sizeof(ins->comment), "%s", comment);
    } else {
        ins->comment[0] = '\0';
    }
    return prog->length++;
}

static int find_column_index(const TableSchema *schema, const char *col_name) {
    for (uint8_t i = 0; i < schema->column_count; i++) {
        if (strcmp(schema->columns[i].name, col_name) == 0) {
            return (int)i;
        }
    }
    return -1;
}

static int value_equals(const Value *a, const Value *b) {
    if (a->type != b->type) return 0;
    if (a->type == COL_INT) return a->int_val == b->int_val;
    return strcmp(a->text_val, b->text_val) == 0;
}

/* --- Compiler: Statement -> VmProgram --- */

int vm_compile(Pager *pager,
               const Statement *stmt,
               VmProgram *out_prog,
               char *err_buf,
               size_t err_size) {
    if (pager == NULL || stmt == NULL || out_prog == NULL) {
        set_err(err_buf, err_size, "Invalid arguments to vm_compile");
        return -1;
    }

    memset(out_prog, 0, sizeof(*out_prog));
    out_prog->stmt = *stmt;

    if (stmt->type == STMT_BEGIN) {
        snprintf(out_prog->query_plan, sizeof(out_prog->query_plan), "BEGIN TRANSACTION");
        emit(out_prog, OP_BEGIN_TX, 0, 0, "start transaction");
        emit(out_prog, OP_HALT, 0, 0, "done");
        return 0;
    }
    if (stmt->type == STMT_COMMIT) {
        snprintf(out_prog->query_plan, sizeof(out_prog->query_plan), "COMMIT TRANSACTION");
        emit(out_prog, OP_COMMIT_TX, 0, 0, "commit transaction");
        emit(out_prog, OP_HALT, 0, 0, "done");
        return 0;
    }
    if (stmt->type == STMT_ROLLBACK) {
        snprintf(out_prog->query_plan, sizeof(out_prog->query_plan), "ROLLBACK TRANSACTION");
        emit(out_prog, OP_ROLLBACK_TX, 0, 0, "rollback transaction");
        emit(out_prog, OP_HALT, 0, 0, "done");
        return 0;
    }

    if (stmt->type == STMT_CREATE_TABLE) {
        snprintf(out_prog->query_plan, sizeof(out_prog->query_plan),
                 "CREATE TABLE %s", stmt->table_name);
        emit(out_prog, OP_CREATE_TABLE, 0, 0, "register schema in catalog");
        emit(out_prog, OP_HALT, 0, 0, "done");
        return 0;
    }

    /* All remaining statements require an existing table schema */
    TableSchema schema;
    if (catalog_find(pager, stmt->table_name, &schema) != CATALOG_OK) {
        set_err(err_buf, err_size, "Table not found in catalog");
        return -1;
    }

    if (stmt->type == STMT_INSERT) {
        snprintf(out_prog->query_plan, sizeof(out_prog->query_plan),
                 "INSERT INTO %s", stmt->table_name);
        emit(out_prog, OP_OPEN_TABLE, 0, 0, "open table schema");
        emit(out_prog, OP_INSERT_ROW, 0, 0, "append row & update B+ tree index");
        emit(out_prog, OP_HALT, 0, 0, "done");
        return 0;
    }

    if (stmt->type == STMT_SELECT || stmt->type == STMT_DELETE) {
        int where_idx = -1;
        if (stmt->has_where) {
            where_idx = find_column_index(&schema, stmt->where_column);
            if (where_idx < 0 || schema.columns[where_idx].type != stmt->where_value.type) {
                set_err(err_buf, err_size, "Invalid WHERE column or value type");
                return -1;
            }
        }

        int pk_idx = schema_primary_key_index(&schema);
        int is_delete = (stmt->type == STMT_DELETE);
        OpCode action_op = is_delete ? OP_DELETE_CURRENT : OP_EMIT_ROW;
        const char *action_comment = is_delete ? "tombstone row & remove key" : "output row";

        /* Plan A: Primary key equality -> B+ tree index lookup */
        if (stmt->has_where && where_idx == pk_idx && pk_idx >= 0) {
            int32_t key = stmt->where_value.int_val;
            snprintf(out_prog->query_plan, sizeof(out_prog->query_plan),
                     "SEARCH TABLE %s USING PRIMARY KEY B+ TREE INDEX (%s = %d)",
                     stmt->table_name, stmt->where_column, key);

            emit(out_prog, OP_OPEN_TABLE, 0, 0, "open table schema");
            int seek_addr = emit(out_prog, OP_INDEX_SEEK, key, 0,
                                 "lookup key in B+ tree");
            if (!is_delete) {
                emit(out_prog, OP_READ_BY_LOC, 0, 0, "read row from data page");
            }
            emit(out_prog, action_op, 0, 0, action_comment);
            int halt_addr = emit(out_prog, OP_HALT, 0, 0, "done");

            /* Patch jump target if key is not found */
            out_prog->code[seek_addr].p2 = halt_addr;
            return 0;
        }

        /* Plan B: Full table scan using Cursor (with optional WHERE filter) */
        if (stmt->has_where) {
            snprintf(out_prog->query_plan, sizeof(out_prog->query_plan),
                     "SCAN TABLE %s WITH FILTER (%s = ?)",
                     stmt->table_name, stmt->where_column);
        } else {
            snprintf(out_prog->query_plan, sizeof(out_prog->query_plan),
                     "SCAN TABLE %s", stmt->table_name);
        }

        emit(out_prog, OP_OPEN_TABLE, 0, 0, "open table schema");
        int open_cursor_addr = emit(out_prog, OP_CURSOR_OPEN, 0, 0,
                                    "position cursor on first active row");
        int loop_start = emit(out_prog, OP_CURSOR_READ, 0, 0, "read current row");

        int filter_addr = -1;
        if (stmt->has_where) {
            filter_addr = emit(out_prog, OP_FILTER_EQ, where_idx, 0,
                               "skip row if WHERE column != value");
        }

        emit(out_prog, action_op, 0, 0, action_comment);
        int next_addr = emit(out_prog, OP_CURSOR_NEXT, 0, loop_start,
                             "advance cursor and loop");
        int halt_addr = emit(out_prog, OP_HALT, 0, 0, "done");

        /* Patch jump targets */
        out_prog->code[open_cursor_addr].p2 = halt_addr;
        if (filter_addr >= 0) {
            out_prog->code[filter_addr].p2 = next_addr;
        }
        return 0;
    }

    set_err(err_buf, err_size, "Unsupported statement type");
    return -1;
}

/* --- EXPLAIN Printers --- */

void vm_print_explain(const VmProgram *prog, FILE *out) {
    if (prog == NULL || out == NULL) return;
    fprintf(out, "%-5s %-16s %-6s %-6s %s\n", "ADDR", "OPCODE", "P1", "P2", "COMMENT");
    for (int i = 0; i < prog->length; i++) {
        const Instruction *ins = &prog->code[i];
        fprintf(out, "%-5d %-16s %-6d %-6d %s\n",
                i, opcode_name(ins->opcode), ins->p1, ins->p2, ins->comment);
    }
}

void vm_print_query_plan(const VmProgram *prog, FILE *out) {
    if (prog == NULL || out == NULL) return;
    fprintf(out, "QUERY PLAN: %s\n", prog->query_plan);
}

/* --- Bytecode Virtual Machine Execution Loop --- */

int vm_execute(Pager *pager,
               const VmProgram *prog,
               FILE *out,
               int *out_row_count) {
    if (pager == NULL || prog == NULL) {
        return -1;
    }

    TableSchema schema;
    memset(&schema, 0, sizeof(schema));
    int table_opened = 0;

    Cursor cursor;
    memset(&cursor, 0, sizeof(cursor));

    Row current_row;
    memset(&current_row, 0, sizeof(current_row));
    RowLocation current_loc = { 0, 0 };

    int rows_affected = 0;
    int pc = 0; /* program counter */

    while (pc >= 0 && pc < prog->length) {
        const Instruction *ins = &prog->code[pc];

        switch (ins->opcode) {
            case OP_HALT:
                if (out_row_count != NULL) {
                    *out_row_count = rows_affected;
                }
                return 0;

            case OP_CREATE_TABLE: {
                int rc = catalog_add(pager, &prog->stmt.create_schema);
                if (rc != CATALOG_OK) {
                    if (out != NULL) {
                        fprintf(out, "Error: could not create table '%s' (code %d)\n",
                                prog->stmt.table_name, rc);
                    }
                    return -1;
                }
                if (out != NULL) {
                    fprintf(out, "Table '%s' created.\n", prog->stmt.table_name);
                }
                pc++;
                break;
            }

            case OP_OPEN_TABLE:
                if (catalog_find(pager, prog->stmt.table_name, &schema) != CATALOG_OK) {
                    return -1;
                }
                table_opened = 1;
                pc++;
                break;

            case OP_INSERT_ROW: {
                if (!table_opened) return -1;
                int pk_idx = schema_primary_key_index(&schema);
                int32_t pk_key = 0;

                if (pk_idx >= 0) {
                    if ((uint8_t)pk_idx >= prog->stmt.insert_row.value_count ||
                        prog->stmt.insert_row.values[pk_idx].type != COL_INT) {
                        return -1;
                    }
                    pk_key = prog->stmt.insert_row.values[pk_idx].int_val;
                    RowLocation existing;
                    if (btree_search(pager, schema.index_root_page, pk_key, &existing) == BTREE_OK) {
                        if (out != NULL) {
                            fprintf(out, "Error: duplicate primary key %d.\n", pk_key);
                        }
                        return -1;
                    }
                }

                RowLocation loc;
                if (table_insert_row(pager, &schema, &prog->stmt.insert_row, &loc) != TABLE_OK) {
                    return -1;
                }
                if (pk_idx >= 0) {
                    uint32_t old_root = schema.index_root_page;
                    if (btree_insert(pager, &schema.index_root_page, pk_key, loc) != BTREE_OK) {
                        return -1;
                    }
                    if (schema.index_root_page != old_root &&
                        catalog_update(pager, &schema) != CATALOG_OK) {
                        return -1;
                    }
                }
                rows_affected = 1;
                pc++;
                break;
            }

            case OP_INDEX_SEEK: {
                if (!table_opened) return -1;
                if (btree_search(pager, schema.index_root_page, ins->p1, &current_loc) == BTREE_OK) {
                    pc++;
                } else {
                    pc = ins->p2;
                }
                break;
            }

            case OP_READ_BY_LOC:
                if (!table_opened) return -1;
                if (table_read_row(pager, &schema, current_loc, &current_row) != TABLE_OK) {
                    return -1;
                }
                pc++;
                break;

            case OP_CURSOR_OPEN:
                if (!table_opened) return -1;
                if (cursor_open(&cursor, pager, &schema) != 0) {
                    return -1;
                }
                pc = cursor_at_end(&cursor) ? ins->p2 : (pc + 1);
                break;

            case OP_CURSOR_READ:
                if (cursor_read(&cursor, &current_row, &current_loc) != 0) {
                    return -1;
                }
                pc++;
                break;

            case OP_FILTER_EQ:
                if (value_equals(&current_row.values[ins->p1], &prog->stmt.where_value)) {
                    pc++;
                } else {
                    pc = ins->p2;
                }
                break;

            case OP_EMIT_ROW:
                print_row(out, &schema, &current_row);
                rows_affected++;
                pc++;
                break;

            case OP_DELETE_CURRENT: {
                if (!table_opened) return -1;
                int pk_idx = schema_primary_key_index(&schema);

                /* If we came from OP_INDEX_SEEK without OP_READ_BY_LOC, key is in where_value */
                int32_t pk_key = 0;
                if (pk_idx >= 0) {
                    if (current_row.value_count == schema.column_count) {
                        pk_key = current_row.values[pk_idx].int_val;
                    } else {
                        pk_key = prog->stmt.where_value.int_val;
                    }
                }

                if (table_delete_row(pager, &schema, current_loc) == TABLE_OK) {
                    if (pk_idx >= 0) {
                        btree_delete(pager, schema.index_root_page, pk_key);
                    }
                    rows_affected++;
                }
                pc++;
                break;
            }

            case OP_CURSOR_NEXT:
                if (cursor_next(&cursor) != 0) {
                    return -1;
                }
                pc = cursor_at_end(&cursor) ? (pc + 1) : ins->p2;
                break;

            case OP_BEGIN_TX:
            case OP_COMMIT_TX:
            case OP_ROLLBACK_TX:
                /* Handled by TransactionManager in M7; no-op when running standalone */
                pc++;
                break;
        }
    }

    if (out_row_count != NULL) {
        *out_row_count = rows_affected;
    }
    return 0;
}

int vm_run_sql(Pager *pager,
               const char *sql,
               FILE *out,
               int *out_row_count) {
    Statement stmt;
    char err[128];
    if (sql_parse(sql, &stmt, err, sizeof(err)) != 0) {
        if (out != NULL) {
            fprintf(out, "Parse error: %s\n", err);
        }
        return -1;
    }

    VmProgram prog;
    if (vm_compile(pager, &stmt, &prog, err, sizeof(err)) != 0) {
        if (out != NULL) {
            fprintf(out, "Compile error: %s\n", err);
        }
        return -1;
    }

    if (stmt.explain_mode == EXPLAIN_BYTECODE) {
        vm_print_explain(&prog, out);
        return 0;
    }
    if (stmt.explain_mode == EXPLAIN_QUERY_PLAN) {
        vm_print_query_plan(&prog, out);
        return 0;
    }

    return vm_execute(pager, &prog, out, out_row_count);
}
