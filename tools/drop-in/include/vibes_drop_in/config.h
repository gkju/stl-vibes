#pragma once
#pragma GCC system_header

#include <bits/c++config.h>

#if __cplusplus < 202002L
#error "stl-vibes: the drop-in headers need C++20 in every file of the program"
#endif

// libstdc++'s debug mode has containers of its own. They stay.
#ifdef _GLIBCXX_DEBUG
#define VIBES_KEEP_MAP
#define VIBES_KEEP_SET
#define VIBES_KEEP_UNORDERED
#define VIBES_DROP_IN_MARK "__vibes_drop_in_debug"
#else

// Becomes part of the linker name of every function and variable whose type has one
// of our containers in it. Without it, a function that only returns a std::map would
// have the same name in a library that was built with the original.
#define VIBES_DROP_IN_TAG __attribute__((__abi_tag__("vibes")))

// Tells the link check in compiler.py how this object file was built. Our containers
// can have different layouts with AVX-512. The priority queue also differs with AVX2.
#if defined(__AVX512F__) && defined(__AVX512BW__)
#define VIBES_DROP_IN_MARK "__vibes_drop_in_avx512"
#elif defined(VIBES_USE_PRIORITY_QUEUE) && defined(__AVX2__)
#define VIBES_DROP_IN_MARK "__vibes_drop_in_avx2"
#else
#define VIBES_DROP_IN_MARK "__vibes_drop_in_plain"
#endif
#endif
__asm__(".weak " VIBES_DROP_IN_MARK "\n.set " VIBES_DROP_IN_MARK ", 1");
