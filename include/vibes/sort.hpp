#pragma once

#include "detail/simd.hpp"
#include "detail/narrow_sort.hpp"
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
#elif VIBES_NARROW == 32
    if constexpr (detail::narrow::sortable<I>) {
        using T = std::iter_value_t<I>;
        constexpr bool down = detail::sorting::sorts_down<Compare, T>;
        if constexpr (detail::sorting::sorts_up<Compare, T> || down) {
            if (!std::is_constant_evaluated())
                return detail::narrow::vector_sort<detail::narrow::order<T, down>>(std::to_address(first), static_cast<std::size_t>(last - first));
        }
    }
#endif
    std::sort(first, last, comp);
}

template<class I>
VIBES_SORT_INLINE constexpr void sort(I first, I last) {
    // The host can have a different default comparison for proxy references.
    if constexpr (std::contiguous_iterator<I>) vibes::sort(first, last, std::less<>{});
    else std::sort(first, last);
}

} // namespace vibes
