# Stands for existing software: C and C++, an exported static library, a shared
# library, and no mention of the shim.
cmake_minimum_required(VERSION 3.20)
project(existing LANGUAGES C)
add_library(plain STATIC plain.c)
project(existing_cxx LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 11)
set(CMAKE_CXX_EXTENSIONS OFF)
add_library(ranks STATIC ranks.cpp)
add_library(totals SHARED totals.cpp)
add_executable(app app.cpp)
target_link_libraries(app PRIVATE ranks totals plain)
install(TARGETS ranks totals EXPORT existing ARCHIVE DESTINATION lib LIBRARY DESTINATION lib)
install(EXPORT existing DESTINATION lib/cmake/existing)
