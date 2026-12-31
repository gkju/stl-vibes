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

namespace std {
using vibes::unordered_map;
using vibes::unordered_multimap;
}
#endif
