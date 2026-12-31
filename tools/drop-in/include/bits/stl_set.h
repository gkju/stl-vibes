// Stands in front of libstdc++'s <bits/stl_set.h>. See tools/drop-in/README.md.
#pragma GCC system_header
#include "../vibes_drop_in/config.h"
#ifdef VIBES_KEEP_SET
#include_next <bits/stl_set.h>
#elif !defined(VIBES_DROP_IN_SET)
#define VIBES_DROP_IN_SET

#include <bits/stl_tree.h>
#include <initializer_list>
#include "../vibes_drop_in/open.h"
#include_next <bits/stl_set.h>
#include "../vibes_drop_in/close.h"

#include "../vibes_drop_in/allocators.h"
namespace vibes { template<class, class, class> class VIBES_DROP_IN_TAG set; }
#include <vibes/set.hpp>

namespace vibes {
template<class Key, class Compare, class Allocator> requires drop_in::own_allocator<Allocator>
class set<Key, Compare, Allocator> : public std::__standard::set<Key, Compare, Allocator> {
    using original = std::__standard::set<Key, Compare, Allocator>;
public:
    using original::original;
    using original::operator=;
    set() = default;
};
}
#include "../vibes_drop_in/another.h"

namespace std {
#ifdef VIBES_DROP_IN_ALLOCATOR
template<class K, class Compare = std::less<K>, class A = vibes::drop_in::another<K>>
using set = VIBES_DROP_IN_FROM::set<K, Compare, A>;
#else
using vibes::set;
#endif
}
#endif
