#include "pager.h"
#include "parser.h"
#include "schema.h"
#include "transaction.h"
#include "vm.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static void print_help(void) {
    printf("TinyDB SQL commands:\n");
    printf("  CREATE TABLE <name> (<col> INT|TEXT [PRIMARY KEY], ...);\n");
    printf("  INSERT INTO <name> VALUES (<v1>, <v2>, ...);\n");
    printf("  SELECT * FROM <name> [WHERE <col> = <val>];\n");
    printf("  DELETE FROM <name> [WHERE <col> = <val>];\n");
    printf("  EXPLAIN <sql>;\n");
    printf("  EXPLAIN QUERY PLAN <sql>;\n");
    printf("  BEGIN; | COMMIT; | ROLLBACK;\n");
    printf("Meta commands:\n");
    printf("  .tables   List all tables and columns in the catalog\n");
    printf("  .help     Show this help message\n");
    printf("  .exit     Close database and quit\n");
}

static void print_tables(Pager *pager) {
    uint32_t count = 0;
    if (catalog_count(pager, &count) != CATALOG_OK) {
        printf("Error reading catalog.\n");
        return;
    }
    if (count == 0) {
        printf("(no tables)\n");
        return;
    }
    for (uint32_t i = 0; i < count; i++) {
        TableSchema schema;
        if (catalog_get(pager, i, &schema) != CATALOG_OK) continue;

        printf("%s (", schema.name);
        for (uint8_t c = 0; c < schema.column_count; c++) {
            const Column *col = &schema.columns[c];
            if (c > 0) printf(", ");
            printf("%s %s%s",
                   col->name,
                   (col->type == COL_INT) ? "INT" : "TEXT",
                   col->primary_key ? " PRIMARY KEY" : "");
        }
        printf(")\n");
    }
}

static char *trim_whitespace(char *s) {
    while (*s && isspace((unsigned char)*s)) s++;
    size_t len = strlen(s);
    while (len > 0 && isspace((unsigned char)s[len - 1])) {
        s[--len] = '\0';
    }
    return s;
}

static void run_line(Pager *pager, TransactionManager *tm, const char *sql) {
    Statement stmt;
    char err[128];
    if (sql_parse(sql, &stmt, err, sizeof(err)) != 0) {
        printf("Parse error: %s\n", err);
        return;
    }

    /* Transaction control statements are handled by TransactionManager */
    if (stmt.explain_mode == EXPLAIN_NONE) {
        if (stmt.type == STMT_BEGIN) {
            if (tx_begin(tm) == 0) printf("Transaction started.\n");
            else printf("Error: a transaction is already active.\n");
            return;
        }
        if (stmt.type == STMT_COMMIT) {
            if (tx_commit(tm) == 0) printf("Transaction committed.\n");
            else printf("Error: no active transaction to commit.\n");
            return;
        }
        if (stmt.type == STMT_ROLLBACK) {
            if (tx_rollback(tm) == 0) printf("Transaction rolled back.\n");
            else printf("Error: no active transaction to roll back.\n");
            return;
        }
    }

    VmProgram prog;
    if (vm_compile(pager, &stmt, &prog, err, sizeof(err)) != 0) {
        printf("Compile error: %s\n", err);
        return;
    }

    if (stmt.explain_mode == EXPLAIN_BYTECODE) {
        vm_print_explain(&prog, stdout);
        return;
    }
    if (stmt.explain_mode == EXPLAIN_QUERY_PLAN) {
        vm_print_query_plan(&prog, stdout);
        return;
    }

    int rows = 0;
    if (vm_execute(pager, &prog, stdout, &rows) == 0) {
        if (stmt.type == STMT_INSERT) {
            printf("Inserted %d row.\n", rows);
        } else if (stmt.type == STMT_DELETE) {
            printf("Deleted %d row(s).\n", rows);
        } else if (stmt.type == STMT_SELECT && rows == 0) {
            printf("(0 rows)\n");
        }
    }
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        printf("Usage: %s <database-file> [\"SQL statement\"]\n", argv[0]);
        return 1;
    }

    const char *db_path = argv[1];
    Pager pager;
    if (pager_open(&pager, db_path) != 0) {
        fprintf(stderr, "Error: failed to open database '%s'\n", db_path);
        return 1;
    }

    TransactionManager tm;
    int recovered_tx = 0;
    if (tx_init(&tm, &pager, db_path, &recovered_tx) != 0) {
        fprintf(stderr, "Error: failed to initialize WAL/transactions\n");
        pager_close(&pager);
        return 1;
    }

    if (catalog_open(&pager) != CATALOG_OK) {
        fprintf(stderr, "Error: invalid catalog page in '%s'\n", db_path);
        tx_close(&tm);
        pager_close(&pager);
        return 1;
    }

    /* Optional one-shot SQL execution mode: ./tinydb my.db "SELECT * FROM t;" */
    if (argc >= 3) {
        run_line(&pager, &tm, argv[2]);
        tx_close(&tm);
        pager_close(&pager);
        return 0;
    }

    printf("TinyDB ready (%s). Type .help for commands, .exit to quit.\n", db_path);
    if (recovered_tx > 0) {
        printf("Recovered %d committed transaction(s) from WAL.\n", recovered_tx);
    }

    char line[512];
    while (1) {
        printf("%s", tm.active ? "tinydb(tx)> " : "tinydb> ");
        fflush(stdout);

        if (fgets(line, sizeof(line), stdin) == NULL) {
            break;
        }

        char *cmd = trim_whitespace(line);
        if (cmd[0] == '\0') {
            continue;
        }
        if (strcmp(cmd, ".exit") == 0 || strcmp(cmd, ".quit") == 0) {
            break;
        }
        if (strcmp(cmd, ".help") == 0) {
            print_help();
            continue;
        }
        if (strcmp(cmd, ".tables") == 0) {
            print_tables(&pager);
            continue;
        }

        run_line(&pager, &tm, cmd);
    }

    tx_close(&tm);
    pager_close(&pager);
    return 0;
}
