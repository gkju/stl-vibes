#pragma once

#include "allocators.hpp"
#include "distmap.hpp"
#include "distset.hpp"
#include "fast_unordered.hpp"
#include "fastmap.hpp"
#include "fastset.hpp"
#include "map.hpp"
#include "set.hpp"
#include "unordered.hpp"

// Our containers with a pool_allocator, for programs with many small ones at a time.
namespace vibes::pooled {

template<class Key, class Compare = std::less<Key>>
using set = vibes::set<Key, Compare, pool_allocator<Key>>;
template<class Key, class Compare = std::less<Key>>
using multiset = vibes::multiset<Key, Compare, pool_allocator<Key>>;
template<class Key, class Compare = std::less<Key>>
using fastset = vibes::fastset<Key, Compare, pool_allocator<Key>>;
template<class Key, class Compare = std::less<Key>>
using fastfastset = vibes::fastfastset<Key, Compare, pool_allocator<Key>>;
template<class Key, class Compare = std::less<Key>>
using fastwriteset = vibes::fastwriteset<Key, Compare, pool_allocator<Key>>;

template<class Key, class T, class Compare = std::less<Key>>
using map = vibes::map<Key, T, Compare, pool_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Compare = std::less<Key>>
using multimap = vibes::multimap<Key, T, Compare, pool_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Compare = std::less<Key>>
using fastmap = vibes::fastmap<Key, T, Compare, pool_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Compare = std::less<Key>>
using fastfastmap = vibes::fastfastmap<Key, T, Compare, pool_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Compare = std::less<Key>>
using fastwritemap = vibes::fastwritemap<Key, T, Compare, pool_allocator<std::pair<const Key, T>>>;

template<class Key, class Distribution = dist::uniform<>, class Compare = std::less<Key>>
using distset = vibes::distset<Key, Distribution, Compare, pool_allocator<Key>>;
template<class Key, class T, class Distribution = dist::uniform<>, class Compare = std::less<Key>>
using distmap = vibes::distmap<Key, T, Distribution, Compare, pool_allocator<std::pair<const Key, T>>>;

template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using unordered_set = vibes::unordered_set<Key, Hash, Equal, pool_allocator<Key>>;
template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using fast_unordered_set = vibes::fast_unordered_set<Key, Hash, Equal, pool_allocator<Key>>;
template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using fastfast_unordered_set = vibes::fastfast_unordered_set<Key, Hash, Equal, pool_allocator<Key>>;
template<class Key, class T, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using unordered_map = vibes::unordered_map<Key, T, Hash, Equal, pool_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using fast_unordered_map = vibes::fast_unordered_map<Key, T, Hash, Equal, pool_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using fastfast_unordered_map = vibes::fastfast_unordered_map<Key, T, Hash, Equal, pool_allocator<std::pair<const Key, T>>>;

} // namespace vibes::pooled
