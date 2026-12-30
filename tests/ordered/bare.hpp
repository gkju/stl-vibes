// Short names for the sets and maps without iterators, which fastbuffer.hpp builds on.
// Their answers are plain, so the tests of the leaves use them too.
#pragma once
#include <vibes/detail/bare.hpp>

template<class K, class C = std::less<K>, class A = std::allocator<K>>
using bare_set = vibes::detail::bminus::bare_set<K, C, A>;
template<class K, class T, class C = std::less<K>, class A = std::allocator<std::pair<const K, T>>>
using bare_map = vibes::detail::bminus::bare_map<K, T, C, A>;
// With leaves that wait to be sorted, like those of lazyset.
template<class K, class C = std::less<K>, class A = std::allocator<K>>
using unsorted_set = vibes::detail::bminus::bare_set<K, C, A, vibes::detail::bminus::write_layout<K, vibes::detail::bminus::none, C>>;
template<class K, class T, class C = std::less<K>, class A = std::allocator<std::pair<const K, T>>>
using unsorted_map = vibes::detail::bminus::bare_map<K, T, C, A, vibes::detail::bminus::write_layout<K, T, C>>;
