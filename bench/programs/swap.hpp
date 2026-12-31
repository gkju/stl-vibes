#pragma once
// Included ahead of every file of a project, whose std containers and std::sort are renamed to swap_:: by rename.py.
// SWAP picks what they mean: 0 std, 2 vibes, 6 std's hash containers and vibes for the rest.
// SWAP_ALLOC picks their allocator: 0 std's, 1 vibes::pool_allocator, 2 vibes::huge_allocator, 3 the experimental local_allocator.
#if defined(__cplusplus) && __cplusplus >= 202002L
#ifndef SWAP
#define SWAP 0
#endif
#ifndef SWAP_ALLOC
#define SWAP_ALLOC 0
#endif
#include <algorithm>
#include <functional>
#include <map>
#include <set>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#if SWAP
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <vibes/sort.hpp>
#include <vibes/unordered.hpp>
#endif
#if SWAP_ALLOC == 1 || SWAP_ALLOC == 2
#include <vibes/allocators.hpp>
#elif SWAP_ALLOC == 3
#include "allocators/local_allocator.hpp"
#endif
namespace swap_ {
#if SWAP_ALLOC // The same types with another allocator, unless the program names its own.
#if SWAP_ALLOC == 1
template<class T> using alloc = vibes::pool_allocator<T>;
#elif SWAP_ALLOC == 2
template<class T> using alloc = vibes::huge_allocator<T>;
#else
template<class T> using alloc = vibes::local_allocator<T>;
#endif
#if SWAP == 0
namespace from = std;
#else
namespace from = vibes;
#endif
#if SWAP == 2
namespace from_hash = vibes;
#else
namespace from_hash = std;
#endif
template<class K, class T, class C = std::less<K>, class A = alloc<std::pair<const K, T>>> using map = from::map<K, T, C, A>;
template<class K, class T, class C = std::less<K>, class A = alloc<std::pair<const K, T>>> using multimap = from::multimap<K, T, C, A>;
template<class K, class C = std::less<K>, class A = alloc<K>> using set = from::set<K, C, A>;
template<class K, class C = std::less<K>, class A = alloc<K>> using multiset = from::multiset<K, C, A>;
template<class K, class T, class H = std::hash<K>, class E = std::equal_to<K>, class A = alloc<std::pair<const K, T>>> using unordered_map = from_hash::unordered_map<K, T, H, E, A>;
template<class K, class H = std::hash<K>, class E = std::equal_to<K>, class A = alloc<K>> using unordered_set = from_hash::unordered_set<K, H, E, A>;
using from::sort;
#else
#if SWAP == 0
using std::map; using std::set; using std::multimap; using std::multiset; using std::sort;
#else
using vibes::map; using vibes::set; using vibes::multimap; using vibes::multiset; using vibes::sort;
#endif
#if SWAP == 2
using vibes::unordered_map; using vibes::unordered_set;
#else
using std::unordered_map; using std::unordered_set;
#endif
#endif
// The patches name the hottest containers hot_*, so that another type can be tried for those alone.
template<class K, class C = std::less<K>> using hot_set = set<K, C>;
template<class K, class T, class C = std::less<K>> using hot_map = map<K, T, C>;
template<class K, class H = std::hash<K>, class E = std::equal_to<K>> using hot_unordered_set = unordered_set<K, H, E>;
template<class K, class T, class H = std::hash<K>, class E = std::equal_to<K>> using hot_unordered_map = unordered_map<K, T, H, E>;
} // namespace swap_
#endif
