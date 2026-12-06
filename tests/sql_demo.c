#include "pager.h"
#include "parser.h"
#include "schema.h"
#include <assert.h>
#include <stdio.h>

static int run_sql(Pager *pager, const char *sql, int *out_count) {
    Statement stmt;
    char err[128];
    if (sql_parse(sql, &stmt, err, sizeof(err)) != 0) {
        fprintf(stderr, "Parse error on \"%s\": %s\n", sql, err);
        return -1;
    }
    return sql_execute_direct(pager, &stmt, stdout, out_count);
}

int main(int argc, char *argv[]) {
    const char *db_path = (argc >= 2) ? argv[1] : "sql_m5.db";
    remove(db_path);

    Pager pager;
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    /* 1. Create two unrelated tables using SQL */
    assert(run_sql(&pager,
                   "CREATE TABLE students (id INT PRIMARY KEY, name TEXT, age INT);",
                   NULL) == 0);
    assert(run_sql(&pager,
                   "CREATE TABLE products (id INT PRIMARY KEY, price INT);",
                   NULL) == 0);

    /* 2. Insert rows into both tables */
    assert(run_sql(&pager, "INSERT INTO students VALUES (101, 'Alice', 19);", NULL) == 0);
    assert(run_sql(&pager, "INSERT INTO students VALUES (102, 'Bob', 21);", NULL) == 0);
    assert(run_sql(&pager, "INSERT INTO students VALUES (103, 'Cara', 19);", NULL) == 0);
    assert(run_sql(&pager, "INSERT INTO products VALUES (1, 499);", NULL) == 0);
    assert(run_sql(&pager, "INSERT INTO products VALUES (2, 999);", NULL) == 0);

    /* Duplicate primary key must fail */
    assert(run_sql(&pager, "INSERT INTO students VALUES (101, 'Dup', 25);", NULL) != 0);

    /* 3. SELECT * and SELECT ... WHERE (both index lookup and scan filter) */
    int count = 0;
    printf("--- SELECT * FROM students ---\n");
    assert(run_sql(&pager, "SELECT * FROM students;", &count) == 0);
    assert(count == 3);

    printf("--- SELECT * FROM students WHERE id = 102 (B+ tree index) ---\n");
    assert(run_sql(&pager, "SELECT * FROM students WHERE id = 102;", &count) == 0);
    assert(count == 1);

    printf("--- SELECT * FROM students WHERE age = 19 (table scan filter) ---\n");
    assert(run_sql(&pager, "SELECT * FROM students WHERE age = 19;", &count) == 0);
    assert(count == 2);

    /* 4. DELETE by primary key and verify persistence across reopen */
    assert(run_sql(&pager, "DELETE FROM students WHERE id = 102;", &count) == 0);
    assert(count == 1);

    pager_close(&pager);

    /* 5. Reopen DB and check both tables survived */
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    printf("--- After reopen: SELECT * FROM students ---\n");
    assert(run_sql(&pager, "SELECT * FROM students;", &count) == 0);
    assert(count == 2);

    assert(run_sql(&pager, "SELECT * FROM students WHERE id = 102;", &count) == 0);
    assert(count == 0);

    printf("--- After reopen: SELECT * FROM products ---\n");
    assert(run_sql(&pager, "SELECT * FROM products;", &count) == 0);
    assert(count == 2);

    pager_close(&pager);
    printf("All M5 minimal SQL parser & direct executor tests passed!\n");
    return 0;
}
