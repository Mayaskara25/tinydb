#include "pager.h"
#include "schema.h"
#include "vm.h"
#include <assert.h>
#include <stdio.h>

int main(int argc, char *argv[]) {
    const char *db_path = (argc >= 2) ? argv[1] : "vm_m6.db";
    remove(db_path);

    Pager pager;
    assert(pager_open(&pager, db_path) == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    /* 1. Create table and insert rows via the Bytecode VM */
    assert(vm_run_sql(&pager,
                      "CREATE TABLE students (id INT PRIMARY KEY, name TEXT, age INT);",
                      stdout, NULL) == 0);
    assert(vm_run_sql(&pager, "INSERT INTO students VALUES (101, 'Alice', 19);", stdout, NULL) == 0);
    assert(vm_run_sql(&pager, "INSERT INTO students VALUES (102, 'Bob', 21);", stdout, NULL) == 0);
    assert(vm_run_sql(&pager, "INSERT INTO students VALUES (103, 'Cara', 19);", stdout, NULL) == 0);

    /* 2. Inspect EXPLAIN QUERY PLAN for index seek vs table scan */
    printf("\n--- EXPLAIN QUERY PLAN (index lookup) ---\n");
    assert(vm_run_sql(&pager,
                      "EXPLAIN QUERY PLAN SELECT * FROM students WHERE id = 102;",
                      stdout, NULL) == 0);

    printf("\n--- EXPLAIN QUERY PLAN (filtered scan) ---\n");
    assert(vm_run_sql(&pager,
                      "EXPLAIN QUERY PLAN SELECT * FROM students WHERE age = 19;",
                      stdout, NULL) == 0);

    /* 3. Inspect full VM bytecode via EXPLAIN */
    printf("\n--- EXPLAIN (index lookup bytecode) ---\n");
    assert(vm_run_sql(&pager,
                      "EXPLAIN SELECT * FROM students WHERE id = 102;",
                      stdout, NULL) == 0);

    printf("\n--- EXPLAIN (filtered scan bytecode) ---\n");
    assert(vm_run_sql(&pager,
                      "EXPLAIN SELECT * FROM students WHERE age = 19;",
                      stdout, NULL) == 0);

    /* 4. Execute queries through the VM and verify results */
    int count = 0;
    printf("\n--- Execute: SELECT * FROM students WHERE id = 102 ---\n");
    assert(vm_run_sql(&pager, "SELECT * FROM students WHERE id = 102;", stdout, &count) == 0);
    assert(count == 1);

    printf("\n--- Execute: SELECT * FROM students WHERE age = 19 ---\n");
    assert(vm_run_sql(&pager, "SELECT * FROM students WHERE age = 19;", stdout, &count) == 0);
    assert(count == 2);

    /* 5. Execute DELETE through the VM and verify row disappears */
    assert(vm_run_sql(&pager, "DELETE FROM students WHERE id = 102;", stdout, &count) == 0);
    assert(count == 1);

    assert(vm_run_sql(&pager, "SELECT * FROM students;", NULL, &count) == 0);
    assert(count == 2);

    pager_close(&pager);
    printf("\nAll M6 Bytecode VM & EXPLAIN tests passed!\n");
    return 0;
}
