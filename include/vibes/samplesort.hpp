#pragma once

#include "detail/samplesort.hpp"
#include "sort.hpp"

namespace vibes {

// In-place samplesort. Same requirements and results as vibes::sort. Long ranges
// of 32- and 64-bit keys are first split into many buckets at once, which reads
// memory less often. Everything else is passed to vibes::sort. Allocates about
// 1 MiB, and does without if that fails.
template<class I, class Compare>
constexpr void samplesort(I first, I last, Compare comp) {
#if VIBES_SORT_AVX512
    if constexpr (detail::sorting::vector_sortable<I, Compare>) {
        using T = std::iter_value_t<I>;
        if constexpr (detail::sorting::sample_sortable<T>) {
            if (!std::is_constant_evaluated()) {
                if (last - first > 1)
                    detail::sorting::sample_sort<detail::sorting::order<T, detail::sorting::sorts_down<Compare, T>>>(
                        std::to_address(first), static_cast<std::size_t>(last - first));
                return;
            }
        }
    }
#endif
    vibes::sort(first, last, comp);
}

template<class I>
constexpr void samplesort(I first, I last) { vibes::samplesort(first, last, std::less<>{}); }

} // namespace vibes
