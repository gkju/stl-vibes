# cmake -S tests/wrappers -B build -G Ninja && cmake --build build && ctest --test-dir build
cmake_minimum_required(VERSION 3.20)
project(vibes_wrappers_tests CXX)

option(VIBES_SANITIZE "Build with address and undefined behaviour sanitizers" OFF)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

enable_testing()
function(wrappers_test name standard)
  add_executable(${name} wrappers.cpp)
  target_compile_features(${name} PRIVATE cxx_std_${standard})
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../include)
  target_compile_options(${name} PRIVATE -Wall -Wextra ${ARGN})
  if(VIBES_SANITIZE)
    target_compile_options(${name} PRIVATE -O2 -fsanitize=address,undefined -g1)
    target_link_options(${name} PRIVATE -fsanitize=address,undefined)
  endif()
  add_test(NAME ${name} COMMAND ${name})
endfunction()

wrappers_test(wrappers 20)
