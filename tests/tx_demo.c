#include "pager.h"
#include "schema.h"
#include "transaction.h"
#include "vm.h"
#include <assert.h>
#include <stdio.h>

int main(int argc, char *argv[]) {
    const char *db_path = (argc >= 2) ? argv[1] : "tx_m7.db";
    char wal_path[256];
    snprintf(wal_path, sizeof(wal_path), "%s-wal", db_path);

    /* Start fresh */
    remove(db_path);
    remove(wal_path);

    Pager pager;
    TransactionManager tm;
    int recovered = 0;

    assert(pager_open(&pager, db_path) == 0);
    assert(tx_init(&tm, &pager, db_path, &recovered) == 0);
    assert(recovered == 0);
    assert(catalog_open(&pager) == CATALOG_OK);

    assert(vm_run_sql(&pager,
                      "CREATE TABLE accounts (id INT PRIMARY KEY, owner TEXT, balance INT);",
                      NULL, NULL) == 0);

    /* 1. Committed transaction: Alice & Bob must persist */
    assert(tx_begin(&tm) == 0);
    assert(vm_run_sql(&pager, "INSERT INTO accounts VALUES (1, 'Alice', 500);", NULL, NULL) == 0);
    assert(vm_run_sql(&pager, "INSERT INTO accounts VALUES (2, 'Bob', 300);", NULL, NULL) == 0);
    assert(tx_commit(&tm) == 0);

    /* 2. Rolled-back transaction: Ghost must NOT appear */
    assert(tx_begin(&tm) == 0);
    assert(vm_run_sql(&pager, "INSERT INTO accounts VALUES (3, 'Ghost', 9999);", NULL, NULL) == 0);
    /* Visible inside the transaction before rollback */
    int count = 0;
    assert(vm_run_sql(&pager, "SELECT * FROM accounts;", NULL, &count) == 0);
    assert(count == 3);
    assert(tx_rollback(&tm) == 0);

    /* Gone immediately after rollback */
    assert(vm_run_sql(&pager, "SELECT * FROM accounts;", NULL, &count) == 0);
    assert(count == 2);

    /* 3. Simulate crash MID-transaction (pages in WAL, NO commit record) */
    assert(tx_begin(&tm) == 0);
    assert(vm_run_sql(&pager, "INSERT INTO accounts VALUES (4, 'CrashedUncommitted', 111);", NULL, NULL) == 0);
    assert(tx_simulate_crash_in_wal(&tm, 0) == 0);
    tx_close(&tm);
    pager_close(&pager);

    /* Reopen: recovery must discard the uncommitted transaction */
    assert(pager_open(&pager, db_path) == 0);
    assert(tx_init(&tm, &pager, db_path, &recovered) == 0);
    assert(recovered == 0);
    assert(vm_run_sql(&pager, "SELECT * FROM accounts;", NULL, &count) == 0);
    assert(count == 2);

    /* 4. Simulate crash AFTER WAL commit, BEFORE checkpoint to .db */
    assert(tx_begin(&tm) == 0);
    assert(vm_run_sql(&pager, "INSERT INTO accounts VALUES (5, 'RecoveredCara', 750);", NULL, NULL) == 0);
    assert(tx_simulate_crash_in_wal(&tm, 1) == 0);
    tx_close(&tm);
    pager_close(&pager);

    /* Reopen: WAL recovery MUST replay committed transaction and restore Cara! */
    assert(pager_open(&pager, db_path) == 0);
    assert(tx_init(&tm, &pager, db_path, &recovered) == 0);
    assert(recovered == 1);

    printf("--- Accounts after WAL crash recovery ---\n");
    assert(vm_run_sql(&pager, "SELECT * FROM accounts;", stdout, &count) == 0);
    assert(count == 3);

    /* Also verify B+ tree index for RecoveredCara (id = 5) works after recovery */
    assert(vm_run_sql(&pager, "SELECT * FROM accounts WHERE id = 5;", NULL, &count) == 0);
    assert(count == 1);

    tx_close(&tm);
    pager_close(&pager);
    printf("All M7 Transaction + WAL crash recovery tests passed!\n");
    return 0;
}
