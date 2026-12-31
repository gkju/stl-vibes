// Stands in front of libstdc++'s <bits/unordered_set.h>. See tools/drop-in/README.md.
#pragma GCC system_header
#include "../vibes_drop_in/config.h"
#ifdef VIBES_KEEP_UNORDERED
#include_next <bits/unordered_set.h>
#elif !defined(VIBES_DROP_IN_UNORDERED_SET)
#define VIBES_DROP_IN_UNORDERED_SET

#include <functional> // Has <unordered_map> in it, which must not start in the middle of ours.
#include <bits/allocator.h>
#include <bits/functional_hash.h>
#include <bits/hashtable.h>
#include <bits/stl_function.h>
#include <initializer_list>
#include <tuple>
#include "../vibes_drop_in/open.h"
#include_next <bits/unordered_set.h>
#include "../vibes_drop_in/close.h"

#include "../vibes_drop_in/unordered.h"
#include <vibes/unordered.hpp>

namespace vibes::detail::hashing {
template<class Key, class Hash, class Equal, class Allocator> requires drop_in::own_allocator<Allocator>
class stable_table<Key, void, Hash, Equal, Allocator> : public std::__standard::unordered_set<Key, Hash, Equal, Allocator> {
    using original = std::__standard::unordered_set<Key, Hash, Equal, Allocator>;
public:
    using original::original;
    using original::operator=;
    stable_table() = default;
};
template<class Key, class Hash, class Equal, class Allocator> requires drop_in::own_allocator<Allocator>
class multi_table<Key, void, Hash, Equal, Allocator> : public std::__standard::unordered_multiset<Key, Hash, Equal, Allocator> {
    using original = std::__standard::unordered_multiset<Key, Hash, Equal, Allocator>;
public:
    using original::original;
    using original::operator=;
    multi_table() = default;
};
}
#include "../vibes_drop_in/another.h"

namespace std {
#ifdef VIBES_DROP_IN_ALLOCATOR
template<class K, class Hash = std::hash<K>, class Equal = std::equal_to<K>, class A = vibes::drop_in::another<K>>
using unordered_set = VIBES_DROP_IN_FROM::unordered_set<K, Hash, Equal, A>;
template<class K, class Hash = std::hash<K>, class Equal = std::equal_to<K>, class A = vibes::drop_in::another<K>>
using unordered_multiset = VIBES_DROP_IN_FROM::unordered_multiset<K, Hash, Equal, A>;
#else
using vibes::unordered_set;
using vibes::unordered_multiset;
#endif
}
#endif
