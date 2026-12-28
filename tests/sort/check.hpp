#pragma once

#include <cstdio>
#include <cstdlib>

// An emulator is many times slower. Then the largest inputs shrink.
#ifdef EMULATED
inline constexpr bool emulated = true;
#else
inline constexpr bool emulated = false;
#endif

// Like assert, but also in release builds.
#define CHECK(...) \
    ((__VA_ARGS__) ? void() : (std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__), std::abort()))
