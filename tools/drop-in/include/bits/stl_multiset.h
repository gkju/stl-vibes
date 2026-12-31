// Stands in front of libstdc++'s <bits/stl_multiset.h>. See tools/drop-in/README.md.
#pragma GCC system_header
#include "../vibes_drop_in/config.h"
#ifdef VIBES_KEEP_SET
#include_next <bits/stl_multiset.h>
#elif !defined(VIBES_DROP_IN_MULTISET)
#define VIBES_DROP_IN_MULTISET

#include <bits/stl_tree.h>
#include <initializer_list>
#include "../vibes_drop_in/open.h"
#include_next <bits/stl_multiset.h>
#include "../vibes_drop_in/close.h"

#include "../vibes_drop_in/allocators.h"
namespace vibes { template<class, class, class> class VIBES_DROP_IN_TAG multiset; }
#include <vibes/set.hpp>

namespace vibes {
template<class Key, class Compare, class Allocator> requires drop_in::own_allocator<Allocator>
class multiset<Key, Compare, Allocator> : public std::__standard::multiset<Key, Compare, Allocator> {
    using original = std::__standard::multiset<Key, Compare, Allocator>;
public:
    using original::original;
    using original::operator=;
    multiset() = default;
};
}
#include "../vibes_drop_in/another.h"

namespace std {
#ifdef VIBES_DROP_IN_ALLOCATOR
template<class K, class Compare = std::less<K>, class A = vibes::drop_in::another<K>>
using multiset = VIBES_DROP_IN_FROM::multiset<K, Compare, A>;
#else
using vibes::multiset;
#endif
}
#endif
