#pragma once

#include <cstdio>
#include <cstdlib>

// Like assert, but also in release builds.
#define CHECK(...) \
    ((__VA_ARGS__) ? void() : (std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__), std::abort()))
