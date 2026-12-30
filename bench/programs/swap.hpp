#pragma once
// Included ahead of every file of a project, whose std containers and std::sort are renamed to swap_:: by rename.py.
// SWAP picks what they mean: 0 std, 2 vibes, 6 std's hash containers and vibes for the rest.
#if defined(__cplusplus) && __cplusplus >= 202002L
#ifndef SWAP
#define SWAP 0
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
namespace swap_ {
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
// The patches name the hottest containers hot_*, so that another type can be tried for those alone.
template<class K, class C = std::less<K>> using hot_set = set<K, C>;
template<class K, class T, class C = std::less<K>> using hot_map = map<K, T, C>;
template<class K, class H = std::hash<K>, class E = std::equal_to<K>> using hot_unordered_set = unordered_set<K, H, E>;
template<class K, class T, class H = std::hash<K>, class E = std::equal_to<K>> using hot_unordered_map = unordered_map<K, T, H, E>;
} // namespace swap_
#endif
