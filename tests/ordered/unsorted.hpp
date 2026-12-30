// The set that fastbufferset builds on: without iterators, and its leaves wait to be sorted, like those of lazyset.
#pragma once
#include <vibes/fastset.hpp>

template<class K, class C = std::less<K>, class A = std::allocator<K>>
using unsorted_set = vibes::fastfastset<K, C, A, vibes::detail::bminus::write_layout<K, vibes::detail::bminus::none, C>>;
