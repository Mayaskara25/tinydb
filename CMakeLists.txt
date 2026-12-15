cmake_minimum_required(VERSION 3.16)

project(tinydb C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

if(MSVC)
    # /utf-8: source is UTF-8; _CRT_SECURE_NO_WARNINGS: silence strncpy/snprintf "deprecated" noise
    set(TINYDB_WARNINGS /W4 /utf-8)
    add_compile_definitions(_CRT_SECURE_NO_WARNINGS)
else()
    set(TINYDB_WARNINGS -Wall -Wextra -Wpedantic -g)
endif()
add_executable(pager_demo
    tests/page_test.c
    src/pager.c
)

target_include_directories(pager_demo PRIVATE include)

target_compile_options(pager_demo PRIVATE ${TINYDB_WARNINGS})

add_executable(catalog_demo
    tests/catalog_demo.c
    src/pager.c
    src/schema.c
)

target_include_directories(catalog_demo PRIVATE include)

target_compile_options(catalog_demo PRIVATE ${TINYDB_WARNINGS})

add_executable(table_demo
    tests/table_demo.c
    src/pager.c
    src/schema.c
    src/table.c
)

target_include_directories(table_demo PRIVATE include)

target_compile_options(table_demo PRIVATE ${TINYDB_WARNINGS})

add_executable(cursor_demo
    tests/cursor_demo.c
    src/pager.c
    src/schema.c
    src/table.c
    src/cursor.c
)

target_include_directories(cursor_demo PRIVATE include)

target_compile_options(cursor_demo PRIVATE ${TINYDB_WARNINGS})

add_executable(btree_demo
    tests/btree_demo.c
    src/pager.c
    src/schema.c
    src/table.c
    src/btree.c
)

target_include_directories(btree_demo PRIVATE include)

target_compile_options(btree_demo PRIVATE ${TINYDB_WARNINGS})

add_executable(sql_demo
    tests/sql_demo.c
    src/pager.c
    src/schema.c
    src/table.c
    src/cursor.c
    src/btree.c
    src/parser.c
)

target_include_directories(sql_demo PRIVATE include)

target_compile_options(sql_demo PRIVATE ${TINYDB_WARNINGS})

add_executable(vm_demo
    tests/vm_demo.c
    src/pager.c
    src/schema.c
    src/table.c
    src/cursor.c
    src/btree.c
    src/parser.c
    src/vm.c
)

target_include_directories(vm_demo PRIVATE include)

target_compile_options(vm_demo PRIVATE ${TINYDB_WARNINGS})

add_executable(tx_demo
    tests/tx_demo.c
    src/pager.c
    src/schema.c
    src/table.c
    src/cursor.c
    src/btree.c
    src/parser.c
    src/vm.c
    src/wal.c
    src/transaction.c
)

target_include_directories(tx_demo PRIVATE include)

target_compile_options(tx_demo PRIVATE ${TINYDB_WARNINGS})

add_executable(tinydb
    src/main.c
    src/pager.c
    src/schema.c
    src/table.c
    src/cursor.c
    src/btree.c
    src/parser.c
    src/vm.c
    src/wal.c
    src/transaction.c
)

target_include_directories(tinydb PRIVATE include)

target_compile_options(tinydb PRIVATE ${TINYDB_WARNINGS})

add_executable(scan_vs_index_bench
    benchmarks/scan_vs_index_bench.c
    src/pager.c
    src/schema.c
    src/table.c
    src/cursor.c
    src/btree.c
    src/parser.c
    src/vm.c
    src/wal.c
    src/transaction.c
)

target_include_directories(scan_vs_index_bench PRIVATE include)

target_compile_options(scan_vs_index_bench PRIVATE ${TINYDB_WARNINGS})
