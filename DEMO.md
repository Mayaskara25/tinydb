# TinyDB — Demo & Report Screenshot Guide

A quick walkthrough of commands to demonstrate every layer of TinyDB (build, interactive SQL CLI, Bytecode VM `EXPLAIN`, raw binary page format, B+ tree integrity, WAL crash recovery, and performance benchmarks).

---

## 1. Clean Build

Builds all modules, demos, CLI, and benchmark with `-Wall -Wextra -Wpedantic -g`:

```sh
cmake -S . -B build && cmake --build build --clean-first
```

### Windows

Builds natively with MSVC (Visual Studio 2019+ / Build Tools) or MinGW-w64; the
file I/O goes through `include/platform.h`. From a *Developer PowerShell*:

```powershell
cmake -S . -B build
cmake --build build --config Debug
.\build\Debug\tinydb.exe demo.db
```

With the Visual Studio generator, executables land in `build\Debug\` (or
`build\Release\`), so replace `./build/<name>` below with `.\build\Debug\<name>.exe`.
With MinGW (`cmake -S . -B build -G "MinGW Makefiles"`) or Ninja they stay in `build\`.

---

## 2. Interactive SQL CLI (Multiple Tables, CRUD, `DELETE`, Transactions)

Launch the REPL on a fresh database file:

```sh
rm -f demo.db demo.db-wal
./build/tinydb demo.db
```

Run the following commands inside the prompt to demonstrate generic multi-table support, primary keys, tombstoned `DELETE`, and atomic `BEGIN` / `COMMIT` / `ROLLBACK`:

```sql
CREATE TABLE students (id INT PRIMARY KEY, name TEXT, age INT);
CREATE TABLE products (id INT PRIMARY KEY, price INT);
.tables
BEGIN;
INSERT INTO students VALUES (101, 'Alice', 19);
INSERT INTO students VALUES (102, 'Bob', 21);
INSERT INTO products VALUES (1, 499);
COMMIT;
BEGIN;
INSERT INTO students VALUES (103, 'Ghost', 99);
ROLLBACK;
SELECT * FROM students;
DELETE FROM students WHERE id = 101;
SELECT * FROM students;
.exit
```

---

## 3. Bytecode VM: `EXPLAIN` & `EXPLAIN QUERY PLAN`

Shows the difference between a primary-key B+ tree index seek and a filtered full-table scan, along with the compiled VM bytecode instructions:

```sh
./build/vm_demo
```

---

## 4. On-Disk Binary Page Inspection (`xxd`)

Inspect the custom 4096-byte page layout created in Step 2 (`TINYDB01` header on Page 0, `CAT1` catalog on Page 1, `DAT1` data page on Page 2):

```sh
xxd -l 64 demo.db                 # Page 0: TINYDB01 database header
xxd -s 4096 -l 128 demo.db        # Page 1: CAT1 persistent schema catalog
xxd -s 8192 -l 128 demo.db        # Page 2: DAT1 data page + encoded rows
```

---

## 5. B+ Tree Integrity & WAL Crash Recovery

Verifies 1,200 scrambled B+ tree insertions (leaf/internal/root splits) + deletions, and tests both uncommitted-crash discard and committed-WAL crash recovery:

```sh
./build/btree_demo
./build/tx_demo
```

---

## 6. Performance Benchmark (Full Scan vs B+ Tree Index & VM vs Direct)

Inserts 5,000 rows in a single WAL transaction and benchmarks 200 point lookups:

```sh
./build/scan_vs_index_bench
```

---

## Cleanup (Optional)

Remove temporary test database files after taking screenshots (`*.db` and `*.db-wal` are already in `.gitignore`):

```sh
rm -f demo.db demo.db-wal btree_m4.db vm_m6.db tx_m7.db tx_m7.db-wal
```
