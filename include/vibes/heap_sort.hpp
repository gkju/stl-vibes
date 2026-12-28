#pragma once

#include "detail/vector_heap.hpp"

#include <algorithm>
#include <functional>
#include <memory>

namespace vibes {

// Heapsort on a heap of sorted vectors. Takes the same types and orders as
// vibes::sort, in place and in O(n log n) steps for every input. Everything else
// goes to std::make_heap and std::sort_heap. Not stable.
template<class I, class Compare>
constexpr void heap_sort(I first, I last, Compare comp) {
#if VIBES_SORT_AVX512
    if constexpr (detail::sorting::vector_sortable<I, Compare>) {
        if (!std::is_constant_evaluated()) {
            using T = std::iter_value_t<I>;
            using O = detail::sorting::order<T, detail::sorting::sorts_down<Compare, T>>;
            const auto n = static_cast<std::size_t>(last - first);
            if (n < 2) return;
            const auto keys = std::to_address(first);
            if (n <= detail::sorting::base_size<T>) detail::sorting::sort_base<O>(keys, n);
            else if (!detail::sorting::finish_ordered<O>(keys, n)) detail::sorting::heap_sort<O>(keys, n);
            return;
        }
    }
#endif
    std::make_heap(first, last, comp);
    std::sort_heap(first, last, comp);
}

template<class I>
constexpr void heap_sort(I first, I last) { vibes::heap_sort(first, last, std::less<>{}); }

} // namespace vibes
