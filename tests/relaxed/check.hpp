#pragma once

#include <cstdio>
#include <cstdlib>

#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            std::printf("%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); \
            std::exit(1); \
        } \
    } while (false)

#ifndef VIBES_TEST_PART
#define VIBES_TEST_PART -1
#endif
constexpr bool in_part(int p) { return VIBES_TEST_PART < 0 || VIBES_TEST_PART == p; }
