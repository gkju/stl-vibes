# cmake -S tests/distribution -B build -G Ninja && cmake --build build && ctest --test-dir build -j8
cmake_minimum_required(VERSION 3.20)
project(vibes_distribution_tests CXX)

option(VIBES_SANITIZE "Build with address and undefined behaviour sanitizers" OFF)
set(VIBES_ARCH native CACHE STRING "The -march of the vector builds")
option(VIBES_CHECK_SPEED "Fail if something is slower than it should be. Not for shared machines" ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()
string(REPLACE "-DNDEBUG" "" CMAKE_CXX_FLAGS_RELEASE "${CMAKE_CXX_FLAGS_RELEASE}")

enable_testing()
function(options_for name)
  target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../include)
  target_compile_options(${name} PRIVATE -Wall -Wextra -Wno-unused-function ${ARGN})
  if(VIBES_SANITIZE)
    target_compile_options(${name} PRIVATE -fsanitize=address,undefined -g)
    target_link_options(${name} PRIVATE -fsanitize=address,undefined)
  endif()
endfunction()
function(part_test file part suffix)
  set(name ${file}_${part}${suffix})
  add_executable(${name} ${file}.cpp)
  target_compile_definitions(${name} PRIVATE VIBES_TEST_PART=${part})
  options_for(${name} ${ARGN})
  add_test(NAME ${name} COMMAND ${name})
endfunction()

foreach(part 0 1 2 3) # Parts only spread the compile time.
  part_test(sets ${part} "" -march=${VIBES_ARCH})
  part_test(sets ${part} "_scalar" -DVIBES_DISABLE_SIMD)
endforeach()
foreach(part 0 1 2) # Each has its own types of keys and values.
  part_test(fuzz ${part} "" -march=${VIBES_ARCH})
  part_test(fuzz ${part} "_scalar" -DVIBES_DISABLE_SIMD)
endforeach()

add_executable(failures failures.cpp)
options_for(failures -march=${VIBES_ARCH})
add_test(NAME failures COMMAND failures)

add_executable(record record.cpp)
options_for(record -march=${VIBES_ARCH})
add_test(NAME record COMMAND record)

# Record a program, pick its types with the tool, build it again with them.
add_subdirectory(../../tools/profile profile)
function(chosen_test program sum)
  add_executable(${program}_record ${program}.cpp)
  target_compile_definitions(${program}_record PRIVATE VIBES_RECORD)
  set(choices ${CMAKE_CURRENT_BINARY_DIR}/${program})
  add_custom_command(OUTPUT ${choices}.hpp
    COMMAND ${CMAKE_COMMAND} -E env VIBES_TRACE=${program}.trace ${CMAKE_TEST_LAUNCHER} $<TARGET_FILE:${program}_record>
    COMMAND ${CMAKE_TEST_LAUNCHER} $<TARGET_FILE:profile> ${program}.trace --header ${choices}.hpp --json ${choices}.json
    DEPENDS ${program}_record profile VERBATIM)
  add_executable(${program}_chosen ${program}.cpp ${choices}.hpp)
  target_compile_definitions(${program}_chosen PRIVATE CHOSEN)
  target_compile_options(${program}_chosen PRIVATE -include ${choices}.hpp)
  if(VIBES_CHECK_SPEED)
    target_compile_definitions(${program}_chosen PRIVATE CHECK_SPEED)
  endif()
  add_executable(${program}_plain ${program}.cpp)
  foreach(t record plain chosen)
    options_for(${program}_${t} -march=${VIBES_ARCH})
    add_test(NAME ${program}_${t} COMMAND ${program}_${t})
    set_tests_properties(${program}_${t} PROPERTIES PASS_REGULAR_EXPRESSION "^${sum}")
  endforeach()
endfunction()
chosen_test(tuned 8805760289862053333)
chosen_test(odd_names 9155845339658825785)
# The same choices in the form for other tools. Each site has to have a pick.
add_test(NAME choices_json COMMAND ${CMAKE_COMMAND} -DFILE=${CMAKE_CURRENT_BINARY_DIR}/tuned.json -P ${CMAKE_CURRENT_SOURCE_DIR}/choices.cmake)
add_test(NAME odd_names_json COMMAND ${CMAKE_COMMAND} -DFILE=${CMAKE_CURRENT_BINARY_DIR}/odd_names.json -P ${CMAKE_CURRENT_SOURCE_DIR}/odd_names.cmake)
# Every name has a line in the header, but no place in the source has.
add_test(NAME odd_names_header COMMAND ${CMAKE_COMMAND} -DFILE=${CMAKE_CURRENT_BINARY_DIR}/odd_names.hpp -DSITES=${CMAKE_CURRENT_BINARY_DIR}/odd_names.json -P ${CMAKE_CURRENT_SOURCE_DIR}/header.cmake)
