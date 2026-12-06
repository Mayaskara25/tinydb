#ifndef VM_H
#define VM_H

#include "pager.h"
#include "parser.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#define VM_MAX_INSTRUCTIONS 32

/* Bytecode instruction opcodes for TinyDB's virtual machine */
typedef enum {
    OP_HALT = 0,
    OP_CREATE_TABLE,
    OP_OPEN_TABLE,
    OP_INSERT_ROW,
    OP_INDEX_SEEK,      /* p1 = key, p2 = jump addr if not found */
    OP_READ_BY_LOC,     /* read row at current_loc */
    OP_CURSOR_OPEN,     /* p2 = jump addr if table is empty */
    OP_CURSOR_READ,     /* decode current cursor row into current_row/current_loc */
    OP_FILTER_EQ,       /* p1 = column index, p2 = jump addr if not equal */
    OP_EMIT_ROW,        /* print current_row to output stream */
    OP_DELETE_CURRENT,  /* delete row at current_loc (and remove PK from B+ tree) */
    OP_CURSOR_NEXT,     /* p2 = loop-back addr if more rows remain */
    OP_BEGIN_TX,
    OP_COMMIT_TX,
    OP_ROLLBACK_TX
} OpCode;

/* A single bytecode instruction */
typedef struct {
    OpCode opcode;
    int32_t p1;
    int32_t p2;
    char comment[64];
} Instruction;

/* Compiled bytecode program + high-level query plan summary */
typedef struct {
    Instruction code[VM_MAX_INSTRUCTIONS];
    int length;
    char query_plan[128];
    Statement stmt; /* Stores table name, row values, schema, and WHERE value */
} VmProgram;

/* Compile a parsed SQL Statement into a bytecode VmProgram. */
int vm_compile(Pager *pager,
               const Statement *stmt,
               VmProgram *out_prog,
               char *err_buf,
               size_t err_size);

/* Print the VM bytecode table (used by EXPLAIN <sql>). */
void vm_print_explain(const VmProgram *prog, FILE *out);

/* Print the high-level access strategy (used by EXPLAIN QUERY PLAN <sql>). */
void vm_print_query_plan(const VmProgram *prog, FILE *out);

/* Execute a compiled VmProgram against `pager`. */
int vm_execute(Pager *pager,
               const VmProgram *prog,
               FILE *out,
               int *out_row_count);

/*
 * All-in-one helper: parse SQL, compile to bytecode, and either print
 * EXPLAIN / EXPLAIN QUERY PLAN or execute the program.
 */
int vm_run_sql(Pager *pager,
               const char *sql,
               FILE *out,
               int *out_row_count);

#endif
