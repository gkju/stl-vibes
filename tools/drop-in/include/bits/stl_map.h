// Stands in front of libstdc++'s <bits/stl_map.h>. See tools/drop-in/README.md.
#pragma GCC system_header
#include "../vibes_drop_in/config.h"
#ifdef VIBES_KEEP_MAP
#include_next <bits/stl_map.h>
#elif !defined(VIBES_DROP_IN_MAP)
#define VIBES_DROP_IN_MAP

#include <bits/stl_tree.h>
#include <initializer_list>
#include <tuple>
#include "../vibes_drop_in/open.h"
#include_next <bits/stl_map.h>
#include "../vibes_drop_in/close.h"

#include "../vibes_drop_in/allocators.h"
namespace vibes { template<class, class, class, class> class VIBES_DROP_IN_TAG map; }
#include <vibes/map.hpp>

namespace vibes {
template<class Key, class T, class Compare, class Allocator> requires drop_in::own_allocator<Allocator>
class map<Key, T, Compare, Allocator> : public std::__standard::map<Key, T, Compare, Allocator> {
    using original = std::__standard::map<Key, T, Compare, Allocator>;
public:
    using original::original;
    using original::operator=;
    map() = default;
};
}
#include "../vibes_drop_in/another.h"

namespace std {
#ifdef VIBES_DROP_IN_ALLOCATOR
template<class K, class T, class Compare = std::less<K>, class A = vibes::drop_in::another<std::pair<const K, T>>>
using map = VIBES_DROP_IN_FROM::map<K, T, Compare, A>;
#else
using vibes::map;
#endif
}
#endif
