// Containers with another allocator than std's, for programs that don't name one. For measurements, see bench/programs/new-programs.md.
// VIBES_DROP_IN_ALLOCATOR: 1 pool_allocator, 2 huge_allocator, 3 local_allocator. With VIBES_DROP_IN_ORIGINAL the containers are std's own.
#pragma once
#pragma GCC system_header
#include "allocators.h"
#ifdef VIBES_DROP_IN_ALLOCATOR
#if VIBES_DROP_IN_ALLOCATOR == 3
#include "../../../../bench/programs/allocators/local_allocator.hpp"
namespace vibes::drop_in { template<class T> using another = local_allocator<T>; }
#else
#include <vibes/allocators.hpp>
#if VIBES_DROP_IN_ALLOCATOR == 1
namespace vibes::drop_in { template<class T> using another = pool_allocator<T>; }
#else
namespace vibes::drop_in { template<class T> using another = huge_allocator<T>; }
#endif
#endif
namespace vibes::drop_in { template<class T> inline constexpr bool own_allocator<another<T>> = false; }
#ifdef VIBES_DROP_IN_ORIGINAL
#define VIBES_DROP_IN_FROM std::__standard
#else
#define VIBES_DROP_IN_FROM vibes
#endif
#endif
