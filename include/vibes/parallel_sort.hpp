#pragma once

#include "detail/parallel_sort.hpp"
#include "samplesort.hpp"

namespace vibes {

// vibes::samplesort on up to 'threads' threads, or one per hardware thread if
// that is 0. Starts them for this call and joins them before it returns. Uses
// fewer for short ranges, and one for key types that samplesort does not split.
// Needs up to about 1 MiB of memory per thread.
template<class I, class Compare = std::less<>>
void parallel_sort(I first, I last, Compare comp = {}, [[maybe_unused]] std::size_t threads = 0) {
#if VIBES_SORT_AVX512
    if constexpr (detail::sorting::vector_sortable<I, Compare>) {
        using T = std::iter_value_t<I>;
        if constexpr (detail::sorting::sample_sortable<T>) {
            if (last - first > 1)
                detail::sorting::parallel_sort<detail::sorting::order<T, detail::sorting::sorts_down<Compare, T>>>(
                    std::to_address(first), static_cast<std::size_t>(last - first), threads);
            return;
        }
    }
#endif
    vibes::samplesort(first, last, comp);
}

} // namespace vibes
