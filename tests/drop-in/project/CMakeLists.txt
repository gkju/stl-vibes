# A project that knows nothing about us, and asks for C++17.
cmake_minimum_required(VERSION 3.20)
project(untouched CXX)
set(CMAKE_CXX_STANDARD 17)
add_library(index SHARED index.cpp)
add_executable(app app.cpp)
target_link_libraries(app PRIVATE index)
