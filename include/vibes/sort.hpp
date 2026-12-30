#pragma once

#include "detail/sort.hpp"

#include <algorithm>
#include <functional>
#include <memory>

namespace vibes {

// Contiguous 16-, 32- and 64-bit integers, float and double sort with AVX-512
// under std::less or std::greater. Everything else goes to std::sort. As there,
// equal keys keep no particular order and NaN breaks the ordering precondition. With
// NaN the order means nothing, but every key is still there.
template<class I, class Compare>
VIBES_SORT_INLINE constexpr void sort(I first, I last, Compare comp) {
#if VIBES_SORT_AVX512
    if constexpr (detail::sorting::vector_sortable<I, Compare>) {
        if (!std::is_constant_evaluated()) {
            using T = std::iter_value_t<I>;
            if (last - first > 1)
                detail::sorting::vector_sort<detail::sorting::order<T, detail::sorting::sorts_down<Compare, T>>>(
                    std::to_address(first), static_cast<std::size_t>(last - first));
            return;
        }
    }
#endif
    std::sort(first, last, comp);
}

template<class I>
VIBES_SORT_INLINE constexpr void sort(I first, I last) { vibes::sort(first, last, std::less<>{}); }

} // namespace vibes
