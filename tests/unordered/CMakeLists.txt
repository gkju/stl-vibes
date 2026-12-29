# cmake -S tests/unordered -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
cmake_minimum_required(VERSION 3.20)
project(vibes_unordered_tests CXX)

option(VIBES_SANITIZE "Build with address and undefined behaviour sanitizers" OFF)
set(VIBES_ARCH native CACHE STRING "The -march of the vector builds")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

enable_testing()
function(unordered_test part suffix)
  set(name unordered_${part}${suffix})
  add_executable(${name} unordered.cpp)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../include)
  target_compile_definitions(${name} PRIVATE VIBES_TEST_PART=${part})
  target_compile_options(${name} PRIVATE -Wall -Wextra ${ARGN})
  if(VIBES_SANITIZE)
    target_compile_options(${name} PRIVATE -fsanitize=address,undefined -g1)
    target_link_options(${name} PRIVATE -fsanitize=address,undefined)
  endif()
  add_test(NAME ${name} COMMAND ${name})
endfunction()

foreach(part RANGE 3) # Parts only spread the compile time.
  unordered_test(${part} "" -march=${VIBES_ARCH})
  unordered_test(${part} "_scalar" -DVIBES_DISABLE_SIMD)
  unordered_test(${part} "_small_segments" -march=${VIBES_ARCH} -DVIBES_SEGMENT_BYTES=2048) # Splits much earlier.
endforeach()
