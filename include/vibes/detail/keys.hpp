#pragma once

#include "simd.hpp"

#include <limits>

namespace vibes::detail {

// Searches compare each element with a key that may have another type, as in
// find(v.begin(), v.end(), 0) on a vector of bytes. The usual arithmetic
// conversions map distinct elements to distinct values, so at most one element
// value can match. An integer element meets a floating key inexactly, so that
// pair is left out.
template<class V, class K>
concept convertible_key = std::same_as<V, K> ||
    (std::integral<K> && sizeof(K) <= 8) ||
    (std::floating_point<V> && (std::same_as<K, float> || std::same_as<K, double>));

template<class I, class K>
concept keyed_range = lane_range<I> && convertible_key<std::iter_value_t<I>, K>;

template<class I>
inline constexpr bool is_reversed = false;
template<class I>
inline constexpr bool is_reversed<std::reverse_iterator<I>> = lane_range<I>;
template<class I, class K>
concept reversed_range = is_reversed<I> && convertible_key<std::iter_value_t<I>, K>;

// Set 'out' to the one element value equal to the key, or return false.
template<class V, class K>
constexpr bool exact_key(const K& key, V& out) {
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif
    if constexpr (std::same_as<V, float> && std::same_as<K, double>) {
        // Converting a double beyond the range of float is undefined.
        using lim = std::numeric_limits<float>;
        const bool finite = key >= lim::lowest() && key <= lim::max();
        if (!finite && key != lim::infinity() && key != -lim::infinity()) return false;
    }
    out = static_cast<V>(key);
    return out == key;
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
}

// An output iterator may be null when nothing was written.
template<class O>
constexpr O after(O out, std::size_t n) {
    return n ? out + static_cast<std::iter_difference_t<O>>(n) : out;
}

} // namespace vibes::detail
