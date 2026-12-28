# cmake -S tests/classic -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
cmake_minimum_required(VERSION 3.20)
project(vibes_classic_tests CXX)

option(VIBES_SANITIZE "Build with address and undefined behaviour sanitizers" OFF)
set(VIBES_ARCH native CACHE STRING "The -march of the vector builds")
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)

enable_testing()
foreach(library 0 2 3) # std, vibes and fast, as numbered in bench/classic/containers.hpp
  set(name classic_${library})
  add_executable(${name} classic.cpp)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../include)
  target_compile_definitions(${name} PRIVATE LIBRARY=${library})
  target_compile_options(${name} PRIVATE -Wall -Wextra -march=${VIBES_ARCH})
  if(VIBES_SANITIZE)
    target_compile_options(${name} PRIVATE -fsanitize=address,undefined -g)
    target_link_options(${name} PRIVATE -fsanitize=address,undefined)
  endif()
  add_test(NAME ${name} COMMAND ${name})
endforeach()
