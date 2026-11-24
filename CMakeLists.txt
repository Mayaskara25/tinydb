cmake_minimum_required(VERSION 4.0)

project(tinydb C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
add_executable(pager_demo
    tests/page_test.c
    src/pager.c
)

target_include_directories(pager_demo PRIVATE include)

target_compile_options(pager_demo PRIVATE
    -Wall -Wextra -Wpedantic -g
)
