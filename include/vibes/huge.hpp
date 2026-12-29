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

// Our containers with a huge_allocator, for those that grow to many megabytes.
namespace vibes::huge {

template<class Key, class Compare = std::less<Key>>
using set = vibes::set<Key, Compare, huge_allocator<Key>>;
template<class Key, class Compare = std::less<Key>>
using multiset = vibes::multiset<Key, Compare, huge_allocator<Key>>;
template<class Key, class Compare = std::less<Key>>
using fastset = vibes::fastset<Key, Compare, huge_allocator<Key>>;
template<class Key, class Compare = std::less<Key>>
using fastfastset = vibes::fastfastset<Key, Compare, huge_allocator<Key>>;
template<class Key, class Compare = std::less<Key>>
using fastwriteset = vibes::fastwriteset<Key, Compare, huge_allocator<Key>>;

template<class Key, class T, class Compare = std::less<Key>>
using map = vibes::map<Key, T, Compare, huge_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Compare = std::less<Key>>
using multimap = vibes::multimap<Key, T, Compare, huge_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Compare = std::less<Key>>
using fastmap = vibes::fastmap<Key, T, Compare, huge_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Compare = std::less<Key>>
using fastfastmap = vibes::fastfastmap<Key, T, Compare, huge_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Compare = std::less<Key>>
using fastwritemap = vibes::fastwritemap<Key, T, Compare, huge_allocator<std::pair<const Key, T>>>;

template<class Key, class Distribution = dist::uniform<>, class Compare = std::less<Key>>
using distset = vibes::distset<Key, Distribution, Compare, huge_allocator<Key>>;
template<class Key, class T, class Distribution = dist::uniform<>, class Compare = std::less<Key>>
using distmap = vibes::distmap<Key, T, Distribution, Compare, huge_allocator<std::pair<const Key, T>>>;

template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using unordered_set = vibes::unordered_set<Key, Hash, Equal, huge_allocator<Key>>;
template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using fast_unordered_set = vibes::fast_unordered_set<Key, Hash, Equal, huge_allocator<Key>>;
template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using fastfast_unordered_set = vibes::fastfast_unordered_set<Key, Hash, Equal, huge_allocator<Key>>;
template<class Key, class T, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using unordered_map = vibes::unordered_map<Key, T, Hash, Equal, huge_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using fast_unordered_map = vibes::fast_unordered_map<Key, T, Hash, Equal, huge_allocator<std::pair<const Key, T>>>;
template<class Key, class T, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using fastfast_unordered_map = vibes::fastfast_unordered_map<Key, T, Hash, Equal, huge_allocator<std::pair<const Key, T>>>;

} // namespace vibes::huge
