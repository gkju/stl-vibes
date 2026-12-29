#pragma once
#pragma GCC system_header

#include <bits/allocator.h>

namespace std::pmr { template<class> class polymorphic_allocator; }

// libstdc++ asks an allocator for one node at a time, and ours for blocks of many.
// An allocator from the program may only be able to do the first, so containers with
// one keep the original.
namespace vibes::drop_in {
template<class A> inline constexpr bool own_allocator = true;
template<class T> inline constexpr bool own_allocator<std::allocator<T>> = false;
template<class T> inline constexpr bool own_allocator<std::pmr::polymorphic_allocator<T>> = false;
}
