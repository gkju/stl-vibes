#pragma once
#pragma GCC system_header

#include "allocators.h"
#include "config.h"

// All of them first, because <vibes/unordered.hpp> defines them together.
namespace vibes::detail::hashing {
template<class, class, class, class, class> class VIBES_DROP_IN_TAG stable_table;
template<class, class, class, class, class> class VIBES_DROP_IN_TAG multi_table;
}
namespace vibes {
template<class, class, class, class> class VIBES_DROP_IN_TAG unordered_set;
template<class, class, class, class> class VIBES_DROP_IN_TAG unordered_multiset;
template<class, class, class, class, class> class VIBES_DROP_IN_TAG unordered_map;
template<class, class, class, class, class> class VIBES_DROP_IN_TAG unordered_multimap;
}
