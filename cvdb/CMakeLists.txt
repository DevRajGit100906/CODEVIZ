cmake_minimum_required(VERSION 3.16)
project(cvdb VERSION 0.1.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
option(CVDB_STATIC "Link cvdb statically, so it runs on any x86-64 Linux" OFF)
find_package(Threads REQUIRED)
add_library(cvdbcore STATIC
  src/elf_file.cpp
  src/dwarf_info.cpp
  src/line_table.cpp
  src/types.cpp
  src/memory.cpp
  src/registers.cpp
  src/process.cpp
  src/breakpoint.cpp
  src/unwinder.cpp
  src/variables.cpp
  src/stl_decoders.cpp
  src/heap_tracker.cpp
  src/crash.cpp
  src/trace_writer.cpp
  src/stepper.cpp)
target_include_directories(cvdbcore PUBLIC include)
target_compile_options(cvdbcore PRIVATE -Wall -Wextra)
target_compile_definitions(cvdbcore PUBLIC CVDB_VERSION="${PROJECT_VERSION}")
target_link_libraries(cvdbcore PUBLIC Threads::Threads util)
add_executable(cvdb src/main.cpp)
target_link_libraries(cvdb PRIVATE cvdbcore)
target_compile_options(cvdb PRIVATE -Wall -Wextra)
if(CVDB_STATIC)
  target_link_options(cvdb PRIVATE -static -s)
endif()
enable_testing()
add_executable(test_dwarf tests/test_dwarf.cpp)
target_link_libraries(test_dwarf PRIVATE cvdbcore)
add_executable(test_stl tests/test_stl.cpp)
target_link_libraries(test_stl PRIVATE cvdbcore)
target_compile_definitions(test_dwarf PRIVATE CVDB_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(test_stl PRIVATE CVDB_SOURCE_DIR="${CMAKE_CURRENT_SOURCE_DIR}")
add_test(NAME dwarf COMMAND test_dwarf)
add_test(NAME stl COMMAND test_stl $<TARGET_FILE:cvdb>)
install(TARGETS cvdb RUNTIME DESTINATION bin)
