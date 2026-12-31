// Stands in front of libstdc++'s <bits/stl_multimap.h>. See tools/drop-in/README.md.
#pragma GCC system_header
#include "../vibes_drop_in/config.h"
#ifdef VIBES_KEEP_MAP
#include_next <bits/stl_multimap.h>
#elif !defined(VIBES_DROP_IN_MULTIMAP)
#define VIBES_DROP_IN_MULTIMAP

#include <bits/stl_tree.h>
#include <initializer_list>
#include <tuple>
#include "../vibes_drop_in/open.h"
#include_next <bits/stl_multimap.h>
#include "../vibes_drop_in/close.h"

#include "../vibes_drop_in/allocators.h"
namespace vibes { template<class, class, class, class> class VIBES_DROP_IN_TAG multimap; }
#include <vibes/map.hpp>

namespace vibes {
template<class Key, class T, class Compare, class Allocator> requires drop_in::own_allocator<Allocator>
class multimap<Key, T, Compare, Allocator> : public std::__standard::multimap<Key, T, Compare, Allocator> {
    using original = std::__standard::multimap<Key, T, Compare, Allocator>;
public:
    using original::original;
    using original::operator=;
    multimap() = default;
};
}
#include "../vibes_drop_in/another.h"

namespace std {
#ifdef VIBES_DROP_IN_ALLOCATOR
template<class K, class T, class Compare = std::less<K>, class A = vibes::drop_in::another<std::pair<const K, T>>>
using multimap = VIBES_DROP_IN_FROM::multimap<K, T, Compare, A>;
#else
using vibes::multimap;
#endif
}
#endif
