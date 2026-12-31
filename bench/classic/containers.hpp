#pragma once
// The one file that changes between libraries. The programs name only these.
// LIBRARY picks what they mean:
//   0 std        1 EASTL
//   2 vibes      containers that follow the standard, vibes::priority_queue and vibes::sort
//   3 fast       lazy iterators, vibes::priority_queue and vibes::sort
//   4 fastfast   no iterators, vibes::priority_queue and vibes::sort
//   5 sort only  std containers and vibes::sort
//   6 recorded   std containers that write a trace for tools/profile, and vibes::sort
//   7 fitted     distset and distmap with the distribution DISTRIBUTION, and vibes::sort
#ifndef LIBRARY
#define LIBRARY 0
#endif
#include <algorithm>
#include <functional>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>
#include <unordered_set>
#if LIBRARY == 1
#define EASTL_STD_ITERATOR_CATEGORY_ENABLED 1 // Its iterators then work with std::vector.
#include <EASTL/hash_map.h>
#include <EASTL/hash_set.h>
#include <EASTL/map.h>
#include <EASTL/priority_queue.h>
#include <EASTL/set.h>
#include <EASTL/sort.h>
#include <new>
// EASTL's default allocator calls these two overloads. The program provides them.
void* operator new[](std::size_t n, const char*, int, unsigned, const char*, int) { return ::operator new[](n); }
void* operator new[](std::size_t n, std::size_t align, std::size_t, const char*, int, unsigned, const char*, int) {
    return align <= __STDCPP_DEFAULT_NEW_ALIGNMENT__ ? ::operator new[](n) : throw std::bad_alloc();
}
#elif LIBRARY >= 2
#include <vibes/fast_unordered.hpp>
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/priority_queue.hpp>
#include <vibes/set.hpp>
#include <vibes/sort.hpp>
#include <vibes/unordered.hpp>
#if LIBRARY == 6
#include <vibes/record.hpp>
#elif LIBRARY == 7
#include <vibes/distmap.hpp>
#include <vibes/distset.hpp>
#ifndef DISTRIBUTION
#define DISTRIBUTION vibes::dist::uniform<>
#endif
#endif
#endif

namespace dsa {
#if LIBRARY == 0 || LIBRARY == 5
using std::map;
using std::set;
using std::unordered_map;
using std::unordered_set;
#elif LIBRARY == 1
// Same comparison and hash as std, so that only the container differs.
template<class K, class C = std::less<K>> using set = eastl::set<K, C>;
template<class K, class T, class C = std::less<K>> using map = eastl::map<K, T, C>;
template<class K, class H = std::hash<K>> using unordered_set = eastl::hash_set<K, H, std::equal_to<K>>;
template<class K, class T, class H = std::hash<K>> using unordered_map = eastl::hash_map<K, T, H, std::equal_to<K>>;
#elif LIBRARY == 2
using vibes::map;
using vibes::set;
using vibes::unordered_map;
using vibes::unordered_set;
#elif LIBRARY == 3
template<class K, class C = std::less<K>> using set = vibes::fastset<K, C>;
template<class K, class T, class C = std::less<K>> using map = vibes::fastmap<K, T, C>;
template<class K, class H = std::hash<K>> using unordered_set = vibes::fast_unordered_set<K, H>;
template<class K, class T, class H = std::hash<K>> using unordered_map = vibes::fast_unordered_map<K, T, H>;
#elif LIBRARY == 4
template<class K, class C = std::less<K>> using set = vibes::fastfastset<K, C>;
template<class K, class T, class C = std::less<K>> using map = vibes::fastfastmap<K, T, C>;
template<class K, class H = std::hash<K>> using unordered_set = vibes::fastfast_unordered_set<K, H>;
template<class K, class T, class H = std::hash<K>> using unordered_map = vibes::fastfast_unordered_map<K, T, H>;
#elif LIBRARY == 6
template<class K, class C = std::less<K>> using set = vibes::recorded_set<K, C>;
template<class K, class T, class C = std::less<K>> using map = vibes::recorded_map<K, T, C>;
using std::unordered_map;
using std::unordered_set;
#elif LIBRARY == 7
template<class K, class C = std::less<K>> using set = vibes::distset<K, DISTRIBUTION, C>;
template<class K, class T, class C = std::less<K>> using map = vibes::distmap<K, T, DISTRIBUTION, C>;
using std::unordered_map;
using std::unordered_set;
#endif

#if LIBRARY == 0
using std::priority_queue;
using std::sort;
#elif LIBRARY == 1
using eastl::priority_queue;
using eastl::sort;
#else
using vibes::sort;
#if LIBRARY >= 2 && LIBRARY <= 4
using vibes::priority_queue;
#else
using std::priority_queue;
#endif
#endif
} // namespace dsa
