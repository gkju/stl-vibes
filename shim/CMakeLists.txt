cmake_minimum_required(VERSION 3.20)
project(vibes_shim LANGUAGES CXX)

# Works from the library's own build, from another project's add_subdirectory and
# on its own. Link vibes::shim, or see inject.cmake for projects you do not edit.
include(CheckCXXSourceCompiles)
include(CTest)

# start() in src/mode.cpp checks the CPU for the same instructions.
set(kernel_flags -march=x86-64-v4 -mavx512vbmi2 -mtune=native -mprefer-vector-width=512)
set(CMAKE_REQUIRED_FLAGS "-march=x86-64-v4 -mavx512vbmi2 -std=c++20")
check_cxx_source_compiles("
  #include <concepts>
  #include <immintrin.h>
  #if !defined(__x86_64__) || !defined(__LP64__) || !defined(__GLIBCXX__)
  #error
  #endif
  int main() {}" VIBES_SHIM_SUPPORTED)
unset(CMAKE_REQUIRED_FLAGS)

if(NOT VIBES_SHIM_SUPPORTED)
  message(STATUS "vibes shim: needs x86-64, libstdc++ and C++20, so vibes::shim does nothing here")
  add_library(vibes_shim INTERFACE)
  add_library(vibes::shim ALIAS vibes_shim)
  return()
endif()

add_library(vibes_shim STATIC src/kernels.cpp src/mode.cpp)
add_library(vibes::shim ALIAS vibes_shim)
set_target_properties(vibes_shim PROPERTIES
  POSITION_INDEPENDENT_CODE ON
  CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
  ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
# Optimise the kernels in every configuration. Only they get these flags.
target_compile_options(vibes_shim PRIVATE -O3)
set_source_files_properties(src/kernels.cpp PROPERTIES COMPILE_OPTIONS "${kernel_flags}")
target_include_directories(vibes_shim SYSTEM INTERFACE
  "$<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/include>")

if(BUILD_TESTING AND (PROJECT_IS_TOP_LEVEL OR stl_vibes_IS_TOP_LEVEL))
  foreach(standard 11 14 17 20 23)
    add_executable(test_shim_${standard} tests/shim.cpp)
    target_link_libraries(test_shim_${standard} PRIVATE vibes::shim)
    target_compile_options(test_shim_${standard} PRIVATE -Wall -Wextra)
    set_target_properties(test_shim_${standard} PROPERTIES CXX_STANDARD ${standard} CXX_STANDARD_REQUIRED ON)
    add_test(NAME test_shim_${standard} COMMAND test_shim_${standard})
    set_tests_properties(test_shim_${standard} PROPERTIES SKIP_RETURN_CODE 77)
  endforeach()
  # The shared library and the program each report their own calls.
  # Configure and build an untouched project with only -DCMAKE_PROJECT_INCLUDE.
  add_test(NAME test_shim_inject COMMAND ${CMAKE_CTEST_COMMAND}
    --build-and-test "${CMAKE_CURRENT_SOURCE_DIR}/tests/project" "${CMAKE_CURRENT_BINARY_DIR}/injected"
    --build-generator "${CMAKE_GENERATOR}"
    --build-options "-DCMAKE_PROJECT_INCLUDE=${CMAKE_CURRENT_SOURCE_DIR}/inject.cmake"
      "-DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER}" "-DCMAKE_INSTALL_PREFIX=${CMAKE_CURRENT_BINARY_DIR}/installed"
    --test-command ${CMAKE_COMMAND} -E env VIBES_SHIM=stats "${CMAKE_CURRENT_BINARY_DIR}/injected/app")
  set_tests_properties(test_shim_inject PROPERTIES PASS_REGULAR_EXPRESSION "sort +1 calls.*sort +1 calls.*accumulate +1 calls")
endif()
