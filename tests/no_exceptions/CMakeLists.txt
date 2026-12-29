# cmake -S tests/no_exceptions -B build -G Ninja && cmake --build build && ctest --test-dir build
cmake_minimum_required(VERSION 3.20)
project(vibes_no_exceptions_tests CXX)

set(VIBES_ARCH native CACHE STRING "The -march of the vector build")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(Threads REQUIRED)

# Includes every public header, also ones added later.
file(GLOB headers CONFIGURE_DEPENDS RELATIVE ${CMAKE_CURRENT_SOURCE_DIR}/../../include ${CMAKE_CURRENT_SOURCE_DIR}/../../include/vibes/*.hpp)
list(TRANSFORM headers REPLACE "(.+)" "#include \"\\1\"\n")
list(JOIN headers "" all)
file(CONFIGURE OUTPUT all.hpp CONTENT "${all}" @ONLY)

enable_testing()
function(no_exceptions_test name)
  add_executable(${name} no_exceptions.cpp)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../include ${CMAKE_CURRENT_BINARY_DIR})
  target_compile_options(${name} PRIVATE -Wall -Wextra -fno-exceptions ${ARGN})
  target_link_libraries(${name} PRIVATE Threads::Threads)
  add_test(NAME ${name} COMMAND ${name})
  add_test(NAME ${name}_missing_key COMMAND ${name} missing_key)
endfunction()
no_exceptions_test(no_exceptions -march=${VIBES_ARCH})
no_exceptions_test(no_exceptions_scalar -DVIBES_DISABLE_SIMD)
