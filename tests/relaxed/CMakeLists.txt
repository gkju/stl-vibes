# cmake -S tests/relaxed -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
cmake_minimum_required(VERSION 3.20)
project(vibes_relaxed_tests CXX)

option(VIBES_SANITIZE "Build with address and undefined behaviour sanitizers" OFF)
set(VIBES_ARCH native CACHE STRING "The -march of the vector builds")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
string(REPLACE "-DNDEBUG" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")

enable_testing()
function(relaxed_test file part suffix)
  set(name ${file}_${part}${suffix})
  add_executable(${name} ${file}.cpp)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../include)
  target_compile_definitions(${name} PRIVATE VIBES_TEST_PART=${part})
  target_compile_options(${name} PRIVATE -Wall -Wextra ${ARGN})
  if(VIBES_SANITIZE)
    target_compile_options(${name} PRIVATE -fsanitize=address,undefined -fno-sanitize-recover=all -g1)
    target_link_options(${name} PRIVATE -fsanitize=address,undefined)
  endif()
  add_test(NAME ${name} COMMAND ${name})
endfunction()

foreach(part RANGE 3) # Parts only spread the compile time.
  relaxed_test(grow ${part} "" -march=${VIBES_ARCH})
  relaxed_test(grow ${part} "_scalar" -DVIBES_DISABLE_SIMD)
  relaxed_test(grow ${part} "_bits" -march=${VIBES_ARCH} -DVIBES_GROW_BITS_FROM=4096) # As in large tables.
endforeach()
