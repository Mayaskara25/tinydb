# TinyDB — Project Plan

> **Purpose of this file:** Shared source of truth for future chats about building TinyDB. Read this before suggesting implementation steps. Keep it updated as decisions and milestones change. Explain concepts in separate chats without assuming code is finished.

## 1. Goal

Build a **small, embedded relational database engine in C** inspired by SQLite. Start with correct persistence and a page-based B+ tree; later add a simple SQL interface, bytecode VM, transactions/WAL, and optional experiments. This is a **learning project**, not production software. Prefer readable code and small incremental changes over elaborate abstractions or exhaustive edge-case handling.

The original PPT is an outline, **not a strict specification**. Its core ideas are: binary database file, fixed-size pages, pager, records/table/cursors, B+ tree index, simplified `CREATE`/`INSERT`/`SELECT`, and benchmarks. We may change or extend them.

## 2. Working principles (for helpers and future chats)

- **Teach and build incrementally.** Explain *why* a module exists, then implement a small working part, compile, and test before moving on.
- **Keep complexity controlled:** one process, single writer, fixed-size records initially, no network server, no concurrency/MVCC, no full SQL compliance, no complicated distributed systems.
- **Don't claim production crash safety** until it is actually implemented and tested. Explicitly note limitations, especially around disk sync and partial writes.
- Keep public declarations in `include/*.h` and implementations in `src/*.c`.
- Use standard C (C11) plus POSIX file I/O on Linux (`open`, `pread`, `pwrite`, `fsync`, `close`) when useful.
- Avoid blindly dumping the entire project at once. Work milestone by milestone; show commands and minimal tests.
- For new ideas, distinguish **baseline**, **planned**, and **optional/stretch**. Don't quietly expand scope.
- Preserve on-disk format invariants. Serialize fields explicitly using fixed-width integer types rather than dumping padded `struct`s to disk.
- Keep this document's **Progress** section current once a milestone is implemented and tested.

## 3. Initial scope

### Baseline features

1. Open/create a `.db` file and persist data across program runs.
2. Use **4096-byte pages** and a small pager with page-ID-to-file-offset mapping.
3. Store fixed-schema rows initially (e.g. `id: uint32_t`, `name: fixed-size string`, `age: uint8_t`).
4. Support insert, primary-key lookup, and full table scan using a cursor.
5. Implement a **page-based B+ tree** for primary-key indexing (start with leaf pages, add splits and internal nodes).
6. Add a minimal SQL front-end (`CREATE TABLE`, `INSERT`, `SELECT`, simple `WHERE id = ...`; broader grammar later only if needed).
7. Compare indexed lookup, table scan, and query-planner choices with honest benchmarks (not just O(log n) vs O(n)).

### Planned after baseline

8. Small **bytecode VM**: parse/plan SQL into instructions (example: `OPEN_TABLE`, `SEEK_EQ`, `READ_ROW`, `RESULT_ROW`, `HALT`). Add `EXPLAIN` to display instructions and `EXPLAIN QUERY PLAN` to display the higher-level access plan.
9. **Transaction manager under the VM**, with simple transaction APIs. VM may issue `BEGIN_TX`, `COMMIT_TX`, `ROLLBACK_TX` but must not implement storage atomicity by itself.
10. A **simple WAL/recovery design**, implemented and tested independently of SQL/VM where possible. Avoid claiming full durability until write ordering, sync behavior, and recovery rules are defined.

### Optional experiments (choose only after baseline works)

- **Adaptive query planner:** estimate/select table scan vs B+ tree; compare estimates with actual query cost. An index is *not* universally best when many rows match.
- **Page prefetch prediction:** last-page or stride predictor in pager/cache; start by measuring prediction accuracy, then try asynchronous prefetch. Compare with Linux page cache/readahead.
- **Durable jobs:** persist job description, parameters and *transaction-boundary* checkpoints, then resume batches after interruption; don't resume arbitrary partially executed VM instructions. Use WAL-backed atomic updates of data plus checkpoint when possible. Batch-commit jobs are not one atomic million-row transaction.
- Other choices: LRU vs Clock cache; B+ tree vs hash index; bytecode vs direct execution; more advanced JIT only much later.

## 4. Architecture

```text
SQL text
  -> lexer/parser
  -> query representation / planner
  -> optional bytecode compiler
  -> executor / bytecode VM
  -> table + cursor + B+ tree
  -> pager / optional buffer cache
  -> database file

For transactions:
  VM/executor --begin/commit/rollback--> transaction manager
  transaction manager --> WAL + pager/storage operations

Optional durable-job layer sits above the VM and stores job progress
at transaction boundaries, NOT at arbitrary bytecode PCs.
```

### File format (starting proposal)

- **Page size:** 4096 bytes.
- **Page 0:** database header (magic, version, page count, root location and/or schema metadata).
- **Page 1:** table metadata (if needed).
- **Pages 2+:** record/leaf/internal tree pages and subsequently free-list pages.
- Page byte offset = `page_id * 4096`.
- Format is a design proposal; make one clear decision before implementing it. Use little-endian fixed-width encoding (or document a different choice).
- Never expose raw disk-page layout as an arbitrary in-memory `struct` dump.

## 5. Suggested project layout

```text
tinydb/
├── PLAN.md
├── CMakeLists.txt
├── include/
│   ├── pager.h
│   ├── record.h
│   ├── table.h
│   ├── cursor.h
│   ├── btree.h
│   ├── parser.h          # later
│   ├── vm.h              # later
│   ├── transaction.h     # later
│   ├── wal.h             # later
│   ├── cache.h           # optional
│   ├── optimizer.h       # optional
│   └── predictor.h       # optional
├── src/
│   ├── main.c
│   ├── pager.c
│   ├── record.c
│   ├── table.c
│   ├── cursor.c
│   ├── btree.c
│   ├── parser.c          # later
│   ├── vm.c              # later
│   ├── transaction.c     # later
│   ├── wal.c             # later
│   ├── cache.c           # optional
│   ├── optimizer.c       # optional
│   └── predictor.c       # optional
├── tests/
├── benchmarks/
└── build/                 # generated; gitignore
```

**Don't create empty source files just to match this tree.** Add each module when its milestone begins.

## 6. Build system — simple CMake, no handwritten complex Makefile

The user already has some CMake experience. CMake can generate the underlying Makefiles. Start with a minimal `CMakeLists.txt` and update the source list as files are added:

```cmake
cmake_minimum_required(VERSION 3.16)
project(tinydb C)
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_executable(tinydb
    src/main.c
    src/pager.c
    src/record.c
    # Add more .c files when implemented
)
target_include_directories(tinydb PRIVATE include)
target_compile_options(tinydb PRIVATE -Wall -Wextra -Wpedantic -g)
```

Commands:

```sh
cmake -S . -B build
cmake --build build
./build/tinydb students.db
```

For a tiny one-file prototype, plain `gcc` is also fine. **No need to learn advanced Make syntax.** Later add separate test executables using CMake as needed.

## 7. Milestones and acceptance tests

**M0 — Skeleton/build**
- Create `include/`, `src/`, `tests/`, `benchmarks/`, minimal CMake; compile hello-world CLI.
- Pass: `cmake -S . -B build && cmake --build build` succeeds.

**M1 — Records and persistence (without SQL)**
- Define fixed row schema; encode/decode row to bytes; open/create DB; insert/read records.
- Pass: write two records, exit, reopen and verify exact values.

**M2 — Pager and page layout**
- Add page-size constant, header page, `pager_read`/`pager_write`; allocate/track pages.
- Pass: write/read distinct pages, reopen, verify no page overlap and correct offsets.

**M3 — Tables and cursors**
- Pack rows into data pages; scan via cursor; handle crossing page boundaries.
- Pass: insert more rows than fit in one page; full scan returns all in correct order (or explicitly defined order).

**M4 — B+ tree**
- Primary key -> row location (or use leaf-held records; choose one scheme and document it), leaf search/insert, splits, internal nodes, root splits.
- Pass: insert enough keys to cause multiple splits and verify lookup for every key, including after reopen. Check sorted leaves and tree invariants.

**M5 — Minimal SQL**
- Lexer/parser and executor for selected statements; good error messages are helpful but don't implement a full SQL grammar.
- Pass: `CREATE TABLE`, `INSERT`, `SELECT *`, `SELECT ... WHERE id = N` work after reopen.

**M6 — VM + explain**
- Introduce instruction enum/program/cursor and interpreter; `EXPLAIN` outputs bytecode, `EXPLAIN QUERY PLAN` outputs chosen strategy. Start only after direct execution works.
- Pass: same SQL results via VM and direct executor on test data.

**M7 — Transactions + WAL + restart**
- Transaction begin/write/commit/rollback through a lower-level transaction manager. Define WAL records and recovery order before coding.
- Pass: process-kill tests at controlled points recover committed changes, don't expose partial uncommitted changes. Note `SIGKILL` is not a full power-loss test.

**M8 — Benchmarks + ONE optional extension**
- Test different table sizes, cache sizes and selectivities; collect latency and page-access counters. Implement either adaptive planning, stride prefetch, or durable jobs (not all at once).
- Pass: reproducible benchmark command, results and limitations documented.

## 8. Important design decisions / pitfalls

- B+ tree vs linear scan is a **baseline demonstration**; a better experiment is when an optimizer should choose the index versus a scan.
- SQLite-style `EXPLAIN` can display low-level VM bytecode; `EXPLAIN QUERY PLAN` is a higher-level plan. These are related, not identical.
- Persisting a VM instruction pointer is **not crash-safe transaction recovery**: a crash may occur between data mutation and saving the instruction checkpoint.
- **WAL** protects database state; a **durable job queue** resumes work. They solve different problems.
- Durable jobs should checkpoint **within the same database transaction as the work completed**, or operations must be safely retryable.
- Start with single-process access and simple assumptions; document what isn't supported.
- Keep tests quick and inspectable; Python or a tiny C test program may be used to verify on-disk output.

## 9. Progress (update this in future chats)

- [ ] M0 Skeleton/build
- [ ] M1 Records/persistence
- [ ] M2 Pager
- [ ] M3 Tables/cursors
- [ ] M4 B+ tree
- [ ] M5 SQL front-end
- [ ] M6 VM/EXPLAIN
- [ ] M7 Transactions/WAL
- [ ] M8 Benchmarks/optional extension

**Current next step:** M0. Set up the repository and minimal CMake build, then implement fixed-size record serialization and disk persistence (M1). Do not start WAL, prediction or JIT yet.

## 10. Guidance for future chat sessions

When asked to **build**, first identify the current milestone and give the next small implementation task, code and commands. When asked to **teach**, explain the underlying concepts (OS paging vs DB paging, B+ tree nodes/splits, bytecode VMs, WAL, etc.) without modifying scope or presuming completion. When debugging, ask for the relevant small code snippet/error or inspect provided files and reason from actual project code. Update this plan whenever the real code diverges from it.
