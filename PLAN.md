# TinyDB — Shared Project Plan

**Updated:** 2026-11-24  
**Current milestone:** M3a — persistent generic schema catalog  
**Status:** M0, M1, M2 completed and verified by the user.

> **For every future chat in this project:** Treat this file as the project's implementation guide. Check the current milestone and the user's actual code before suggesting changes. One chat may implement the next milestone; other chats may teach the concepts independently. Mark a milestone complete only after the user confirms its tests pass. This is a learning project, not a production DB.

## 1. The goal

Build a **small, generic, SQLite-inspired embedded relational database in C**. It must eventually support multiple tables and a limited SQL interface such as:

```sql
CREATE TABLE students (id INT PRIMARY KEY, name TEXT, age INT);
CREATE TABLE products (id INT PRIMARY KEY, price INT);
INSERT INTO students VALUES (101, 'Alice', 19);
SELECT * FROM students WHERE id = 101;
```

**Important decision (2026-11-22):** The student-specific `Student` struct in M1 is **only a teaching prototype**, not our final record/storage API. Future disk pages, indexing, schema handling, and query execution MUST NOT assume student fields or hard-coded table names. We will not implement full SQL compatibility or arbitrary types immediately; start with `INT` and bounded `TEXT`, explicit column metadata and fixed-size encoded fields. Keep the format extensible.

The original PPT is background/formality, not a strict specification. Core ideas: custom binary DB file, 4096-byte pages, generic table records, pager, cursor, B+ tree, simplified SQL, measurable performance.

## 2. Design rules

- Teach in **small, compiling, testable steps**. Explain *why*, then give code, build, run, inspect bytes, test persistence.
- Simple Linux C11 + POSIX interfaces; no server, multi-process concurrency, MVCC, distributed systems, or production-grade error framework.
- `include/*.h` holds declarations; `src/*.c` holds implementations. Test programs in `tests/`; benchmarks in `benchmarks/`.
- A single simple **CMakeLists.txt**; no elaborate Makefile.
- On-disk format is made of explicitly encoded bytes; never write raw padded C structs.
- Keep **database paging separate from the OS's virtual-memory paging** (related ideas, different implementation layers).
- Don't treat WAL, `fsync`, process-kill testing, or checkpoints as implemented until verified. A process kill is not a power-failure simulation.
- Don't prematurely build parser/VM/WAL; complete lower layers first.
- Don't silently migrate or overwrite old `.db` files. Version and validate the new format.

## 3. Project structure (create files when needed, not all at once)

```text
tinydb/
├── PLAN.md
├── CMakeLists.txt
├── include/
│   ├── record.h         # M1 teaching prototype; later replaced
│   ├── pager.h          # M2
│   ├── schema.h         # M3a generic column/table definitions + catalog API
│   ├── table.h          # M3
│   ├── cursor.h         # M3
│   ├── btree.h          # M4
│   ├── parser.h         # M5
│   ├── vm.h             # M6
│   ├── transaction.h    # M7
│   └── wal.h            # M7
├── src/
│   ├── main.c           # M1 CLI; replaced/expanded later
│   ├── record.c         # M1 teaching prototype; later replaced
│   ├── pager.c          # M2
│   ├── schema.c         # M3a catalog disk layout/serialization
│   ├── table.c          # M3
│   ├── cursor.c         # M3
│   ├── btree.c          # M4
│   ├── parser.c         # M5
│   ├── vm.c             # M6
│   ├── transaction.c    # M7
│   └── wal.c            # M7
├── tests/
│   ├── pager_demo.c     # M2; isolated pager smoke test
│   └── catalog_demo.c   # M3a; create/list/describe schemas
├── benchmarks/
└── build/                # generated; .gitignore
```

## 4. Storage format and layered architecture

```text
SQL text -> parser / planner -> executor (later VM)
                                  |
                           table + cursor
                                  |
                              B+ tree
                                  |
                        pager / buffer cache
                                  |
                        binary database file

Executor/VM chooses transaction boundaries; lower transaction manager
implements atomicity and WAL. Optional durable jobs live above executor.
```

**M2 pager rules:**
- Exactly **4096 bytes per page**; page offset = `page_id * 4096`.
- **Page 0:** a DB header with magic bytes `TINYDB01` and format version `1`. Don't treat an arbitrary `.db` file as a TinyDB paged file.
- **Page 1 onward:** allocated pages; schema catalog introduced in M3. Data pages and B+ tree pages later. The pager itself only reads/writes byte arrays, and does **not** know about students, tables, or SQL.
- File size must be a multiple of 4096; page count can initially be derived from file size. One process only. No `fsync` guarantee yet.
- **Legacy `students.db` from M1 uses 37-byte flat records and is NOT compatible with M2's format**. Keep it intact; use a fresh `pager_test.db` for M2, and later a new named paged database.

**M3a catalog format (chosen 2026-11-24):** Page 1 is dedicated catalog (`CAT1` at bytes 0–3, LE `uint32_t` table count at bytes 4–7). Fixed slots of **333 bytes**, beginning at byte 8, fit **12 tables** in one page. Slot: 32-byte table name; 1-byte column count; 4-byte LE first data page, 4-byte LE last data page, 4-byte LE B+ tree index-root page (all initially zero); then 8 column slots of 36 bytes each (32-byte name, 1-byte type, 2-byte LE width, 1-byte primary-key flag). Up to 8 columns; `INT` = 4 bytes, `TEXT` = fixed 32 bytes; at most one INT primary key. Do NOT reuse `pager_m2_test.db` (its page 1 is arbitrary demo data). Use a fresh `catalog_m3.db`. Only definitions, not actual rows, are stored in M3a; record encoding and page pointers updated in M3b. This is an intentionally limited learning format.

## 5. Milestones and checks

- [x] **M0 — Skeleton:** `include/`, `src/`, simple CMake, Git, program builds.
- [x] **M1 — Learning prototype:** student `id` (4-byte little endian), `age` (1 byte), `name` (32 bytes) = **37-byte** records; `insert` and `get` persist. User verified `xxd` and 111-byte file with IDs 101, 103, 102. **Do not build the final generic schema on this hardcoded struct.**
- [x] **M2 — Generic pager:** implement `pager_open`, `pager_read`, `pager_write`, `pager_alloc`, `pager_close` in `src/pager.c` + `include/pager.h`. New paged DB receives header page. Add isolated `tests/pager_demo.c`, build `pager_demo` with simple CMake target; existing `tinydb` M1 CLI can remain unchanged. Test two page writes, reopen/read, size = 3×4096, verify offsets and header with `xxd`. **User verified output on 2026-11-24: pages 1/2 contain “Hello from page A/B”; file exactly 12288 bytes.**
- [ ] **M3 — Schema, tables, cursors:** **M3a in progress:** persistent table catalog & schema; **M3b:** generic fixed-width row encoding and storage across data pages; **M3c:** cursor full scan and multi-page inserts. `CREATE TABLE` syntax can be added in M5, but lower-level C APIs must support multiple schemas/tables now. Test reopen and 2+ distinct tables.
- [ ] **M4 — B+ tree:** indexed integer primary key, leaf/internal page encodings, leaf splits, internal/root splits, range-friendly leaf links. Prefer a simple documented mapping key -> record location (or leaf-stored rows, decide before coding). Test numerous keys, tree integrity, reopen.
- [ ] **M5 — Minimal SQL:** `CREATE TABLE`, `INSERT INTO`, `SELECT *`, and `SELECT ... WHERE id = N`, with table names/schema information from the catalog. Minimal lexer/parser and direct execution first. `UPDATE`, `DELETE`, range queries only after baseline if desired.
- [ ] **M6 — Bytecode VM + `EXPLAIN`:** instruction program/VM for the already-working SQL subset. `EXPLAIN` displays VM opcodes; `EXPLAIN QUERY PLAN` displays chosen high-level access strategy. Benchmark VM vs direct executor if desired.
- [ ] **M7 — Transactions + WAL:** lower-level transaction manager controls atomicity/durability/recovery; VM may call `BEGIN_TX`, `COMMIT_TX`, `ROLLBACK_TX` without implementing WAL itself. Define log rules, ordering and sync first; test interrupted transactions and recovery. Don't claim power-loss safety without testing it.
- [ ] **M8 — Benchmarks / one experiment:** choose adaptive scan-vs-index planning, a stride page-prefetch predictor, or WAL-backed durable jobs. Track measurable outcomes; avoid implementing all at once.

## 6. CMake: keep it simple

At M1, `tinydb` compiles `src/main.c src/record.c`. At M2, **add a separate pager test executable** without changing the old prototype:

```cmake
add_executable(pager_demo tests/pager_demo.c src/pager.c)
target_include_directories(pager_demo PRIVATE include)
target_compile_options(pager_demo PRIVATE -Wall -Wextra -Wpedantic -g)
```

Commands:

```sh
cmake -S . -B build
cmake --build build
./build/pager_demo pager_test.db
```

Later, factor common files into a library if doing so actually simplifies linking. Do not introduce complicated CMake abstractions now.

## 7. Future experiments / key ideas

- Index vs scan is about **query selectivity, cache effects and planning**, not proving B+ trees universally faster.
- Pager prediction: initially **measure** last-page/stride prediction accuracy; real prefetch requires overlapping I/O and should be compared with Linux readahead.
- SQL bytecode and query plans differ: SQLite-like `EXPLAIN` may display opcodes; `EXPLAIN QUERY PLAN` summarizes the strategy.
- WAL is for durable database **state**; a durable command/job queue is for resuming **work**. Persisting a VM instruction pointer alone does not make updates crash safe. For batch jobs, make data changes and progress checkpoints atomic within one transaction.
- Optional: buffer cache, hash vs B+ tree index, VM dispatch alternatives, much later native-code/JIT queries.

## 8. Instructions to future assistants

When implementing: identify current confirmed milestone; make **one understandable step** with `include/` and `src/` split, code + commands + expected output. Keep already-working code unless there's a reason to migrate it. When explaining concepts, use the current module as the example. When debugging, use pasted actual code/error rather than guessing. When milestones advance, update both `Progress` and `Current milestone` in this file, and make the updated version available to the user for attachment to Project Sources. **A local/downloaded file or Library copy does not automatically modify Project Sources; don't claim it does.**
