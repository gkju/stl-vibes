// Stands in front of libstdc++'s <bits/unordered_set.h>. See tools/drop-in/README.md.
#pragma GCC system_header
#include "../vibes_drop_in/config.h"
#ifdef VIBES_KEEP_UNORDERED
#include_next <bits/unordered_set.h>
#elif !defined(VIBES_DROP_IN_UNORDERED_SET)
#define VIBES_DROP_IN_UNORDERED_SET

#include <bits/allocator.h>
#include <bits/functional_hash.h>
#include <bits/hashtable.h>
#include <bits/stl_function.h>
#include <initializer_list>
#include <tuple>
#include "../vibes_drop_in/open.h"
#include_next <bits/unordered_set.h>
#include "../vibes_drop_in/close.h"

#include "../vibes_drop_in/allocators.h"
namespace vibes::detail::hashing { template<class, class, class, class, class> class VIBES_DROP_IN_TAG stable_table; }
namespace vibes { template<class, class, class, class> class VIBES_DROP_IN_TAG unordered_set; }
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
}

namespace std {
using vibes::unordered_set;
using __standard::unordered_multiset; // We have none.
}
#endif
