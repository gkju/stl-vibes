# cmake -S tests/standard -B build -G Ninja && cmake --build build && ctest --test-dir build
# Only our own tests of what those two leave out. The tests of libstdc++ and libc++ need run.py, see README.md.
cmake_minimum_required(VERSION 3.20)
project(vibes_standard_tests CXX)

set(VIBES_ARCH native CACHE STRING "The -march of the vector build")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
find_package(Threads REQUIRED)
find_package(TBB QUIET COMPONENTS tbb) # For the parallel algorithms of libstdc++.

enable_testing()
function(standard_test file suffix)
  set(name ${file}${suffix})
  add_executable(${name} ${file}.cpp)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../include)
  target_compile_options(${name} PRIVATE -Wall -Wextra ${ARGN})
  target_link_libraries(${name} PRIVATE Threads::Threads $<$<TARGET_EXISTS:TBB::tbb>:TBB::tbb>)
  add_test(NAME ${name} COMMAND ${name})
endfunction()
standard_test(complexity "" -march=${VIBES_ARCH})
standard_test(complexity _scalar -DVIBES_DISABLE_SIMD)
standard_test(policies "" -march=${VIBES_ARCH})
