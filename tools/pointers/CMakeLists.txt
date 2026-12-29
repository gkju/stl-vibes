# cmake -S tools/pointers -B build/pointers -G Ninja && cmake --build build/pointers && ctest --test-dir build/pointers
# Needs Clang and its development files (Ubuntu: clang-<version>, libclang-<version>-dev and llvm-<version>-dev).
cmake_minimum_required(VERSION 3.20)
project(vibes_element_pointers CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

find_package(Clang REQUIRED CONFIG)
add_executable(element-pointers main.cpp collect.cpp outside.cpp order.cpp types.cpp link.cpp rewrite.cpp)
target_include_directories(element-pointers SYSTEM PRIVATE ${LLVM_INCLUDE_DIRS} ${CLANG_INCLUDE_DIRS})
separate_arguments(definitions UNIX_COMMAND "${LLVM_DEFINITIONS}")
target_compile_definitions(element-pointers PRIVATE ${definitions} "CLANG_RESOURCE_DIR=\"${LLVM_LIBRARY_DIR}/clang/${LLVM_VERSION_MAJOR}\""
  "VIBES_INCLUDE=\"${CMAKE_CURRENT_SOURCE_DIR}/../../include\"")
target_compile_options(element-pointers PRIVATE -Wall -Wextra -Wno-missing-field-initializers)
if(NOT LLVM_ENABLE_RTTI)
  target_compile_options(element-pointers PRIVATE -fno-rtti)
endif()
target_link_libraries(element-pointers PRIVATE clang-cpp LLVM)

enable_testing()
find_package(Python3 REQUIRED COMPONENTS Interpreter)
set(cases ${CMAKE_CURRENT_SOURCE_DIR}/../../tests/pointers)
add_test(NAME element_pointers COMMAND Python3::Interpreter ${cases}/check.py $<TARGET_FILE:element-pointers>)
include(CheckCXXSourceCompiles)
set(CMAKE_REQUIRED_INCLUDES ${CMAKE_CURRENT_SOURCE_DIR}/../../include)
check_cxx_source_compiles("
  #include <vibes/fastmap.hpp>
  #include <vibes/map.hpp>
  #include <vibes/unordered.hpp>
  int main() {}" CONTAINERS_COMPILE) # GCC 13 rejects some versions of them.
if(NOT CONTAINERS_COMPILE)
  message(STATUS "This compiler rejects the containers, so the tests that switch a program are left out")
else()
  if(CMAKE_CXX_COMPILER_ID STREQUAL GNU) # Clang's sanitizers are a separate package on some systems.
    set(sanitize --sanitize)
    # These two build with AddressSanitizer in any case.
    add_test(NAME switch_all_cases COMMAND Python3::Interpreter ${cases}/switch.py $<TARGET_FILE:element-pointers> --compiler ${CMAKE_CXX_COMPILER} --cases)
    add_test(NAME switch_random_programs COMMAND Python3::Interpreter ${cases}/random_programs.py $<TARGET_FILE:element-pointers> --cxx ${CMAKE_CXX_COMPILER} --count 60)
  endif()
  add_test(NAME switch_a_program COMMAND Python3::Interpreter ${cases}/switch.py $<TARGET_FILE:element-pointers> --compiler ${CMAKE_CXX_COMPILER} ${sanitize})
  add_test(NAME switch_a_project COMMAND Python3::Interpreter ${cases}/project.py $<TARGET_FILE:element-pointers> --compiler ${CMAKE_CXX_COMPILER})
  add_test(NAME stl_vibes_command COMMAND Python3::Interpreter ${cases}/command.py $<TARGET_FILE:element-pointers> --compiler ${CMAKE_CXX_COMPILER})
  add_test(NAME switch_classic_programs COMMAND Python3::Interpreter ${cases}/switch.py $<TARGET_FILE:element-pointers> --compiler ${CMAKE_CXX_COMPILER} --classic)
endif()
