cmake_minimum_required(VERSION 4.0)

project(tinydb C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

add_executable(tinydb 
  src/main.c 
  src/record.c 
)

target_include_directories(tinydb PRIVATE include)

target_compile_options(tinydb PRIVATE
    -Wall
    -Wextra
    -Wpedantic
    -g
)
