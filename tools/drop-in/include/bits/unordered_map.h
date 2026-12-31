// Stands in front of libstdc++'s <bits/unordered_map.h>. See tools/drop-in/README.md.
#pragma GCC system_header
#include "../vibes_drop_in/config.h"
#ifdef VIBES_KEEP_UNORDERED
#include_next <bits/unordered_map.h>
#elif !defined(VIBES_DROP_IN_UNORDERED_MAP)
#define VIBES_DROP_IN_UNORDERED_MAP

#include <bits/allocator.h>
#include <bits/functional_hash.h>
#include <bits/hashtable.h>
#include <bits/stl_function.h>
#include <initializer_list>
#include <tuple>
#include "../vibes_drop_in/open.h"
#include_next <bits/unordered_map.h>
#include "../vibes_drop_in/close.h"

// Its searchers name std::unordered_map, which doesn't exist yet if a file includes <unordered_map> first.
#define unordered_map __standard::unordered_map
#include <functional>
#undef unordered_map

#include "../vibes_drop_in/unordered.h"
#include <vibes/unordered.hpp>

namespace vibes::detail::hashing {
template<class Key, class T, class Hash, class Equal, class Allocator> requires (!std::is_void_v<T> && drop_in::own_allocator<Allocator>)
class stable_table<Key, T, Hash, Equal, Allocator> : public std::__standard::unordered_map<Key, T, Hash, Equal, Allocator> {
    using original = std::__standard::unordered_map<Key, T, Hash, Equal, Allocator>;
public:
    using original::original;
    using original::operator=;
    stable_table() = default;
};
template<class Key, class T, class Hash, class Equal, class Allocator> requires (!std::is_void_v<T> && drop_in::own_allocator<Allocator>)
class multi_table<Key, T, Hash, Equal, Allocator> : public std::__standard::unordered_multimap<Key, T, Hash, Equal, Allocator> {
    using original = std::__standard::unordered_multimap<Key, T, Hash, Equal, Allocator>;
public:
    using original::original;
    using original::operator=;
    multi_table() = default;
};
}
#include "../vibes_drop_in/another.h"

namespace std {
#ifdef VIBES_DROP_IN_ALLOCATOR
template<class K, class T, class Hash = std::hash<K>, class Equal = std::equal_to<K>, class A = vibes::drop_in::another<std::pair<const K, T>>>
using unordered_map = VIBES_DROP_IN_FROM::unordered_map<K, T, Hash, Equal, A>;
template<class K, class T, class Hash = std::hash<K>, class Equal = std::equal_to<K>, class A = vibes::drop_in::another<std::pair<const K, T>>>
using unordered_multimap = VIBES_DROP_IN_FROM::unordered_multimap<K, T, Hash, Equal, A>;
#else
using vibes::unordered_map;
using vibes::unordered_multimap;
#endif
}
#endif
