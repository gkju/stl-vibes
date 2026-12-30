#pragma once

#include "keys.hpp"
#include "sequence.hpp"
#include "sort.hpp"

#include <memory>

namespace vibes::detail {

#if VIBES_AVX512
// Each lane is a possible start, including starts whose matches cross a
// vector boundary. The last candidate ends exactly at the input boundary.
template<bool Last, class T>
std::size_t subsequence(const T* p, std::size_t n, const T* pattern, std::size_t m) {
    if (!m) return Last ? n : 0;
    if (m > n) return n;
    constexpr auto w = width<T>;
    const auto first = broadcast(pattern[0]), last = broadcast(pattern[m - 1]);
    const auto count = n - m + 1;
    for (std::size_t done = 0; done < count; done += w) {
        const auto size = std::min(w, count - done);
        const auto start = Last ? count - done - size : done;
        const auto live = active(size);
        const auto load = [&](std::size_t offset) {
            const T* q = p + start + offset;
            return size == w ? _mm512_loadu_si512(q) : load_tail(q, live);
        };
        auto hits = matches<T>(load(0), first) & live;
        if (m > 1) hits &= matches<T>(load(m - 1), last);
        while (hits) {
            const auto lane = Last ? 63 - std::countl_zero(hits) : std::countr_zero(hits);
            const auto pos = start + lane;
            if (m <= 2 || std::equal(pattern + 1, pattern + m - 1, p + pos + 1)) return pos;
            hits &= ~(bits{1} << lane);
        }
    }
    return n;
}

template<class T>
std::size_t repeated(const T* p, std::size_t n, std::size_t count, T value) {
    const auto needle = broadcast(value);
    std::size_t previous = 0;
    for (std::size_t i = 0; i < n; i += width<T>) {
        const auto size = std::min(n - i, width<T>);
        const auto live = active(size);
        const auto v = size == width<T> ? _mm512_loadu_si512(p + i) : load_tail(p + i, live);
        const auto hits = matches<T>(v, needle) & live;
        const std::size_t prefix = std::countr_one(hits);
        if (previous + prefix >= count) return i - previous;
        if (hits == live) {
            previous += size;
            continue;
        }
        // Bit j survives if a run starts at j. Doubling the checked length
        // avoids a scalar loop over individual matches on alternating data.
        if (count <= size && hits) {
            auto starts = hits;
            for (std::size_t k = 1; k < count && starts; k *= 2)
                starts &= starts >> std::min(k, count - k);
            if (starts) return i + std::countr_zero(starts);
        }
        previous = std::countl_one(hits << (64 - size));
    }
    return n;
}

// Binary search down to the one register that holds the answer.
template<bool Upper, bool Down, class T>
std::size_t last_lanes(const T* a, std::size_t& n, T key) {
    std::size_t lo = 0;
    while (n > width<T>) {
        const auto half = n / 2;
        const auto x = a[lo + half - 1];
        // Stated without equality, so that a NaN key gives the answer std gives.
        const bool before = Upper ? !(Down ? x < key : key < x) : (Down ? key < x : x < key);
        // Each step halves n whatever the answer, so only data depends on it.
#if defined(__clang__)
        lo += __builtin_unpredictable(before) ? half : 0;
#else
        lo += half & (std::size_t{0} - before);
#endif
        n -= half;
    }
    return lo;
}

// Only the live lanes of the last partition participate, including when its last element equals the key.
template<bool Upper, bool Down, class T>
std::size_t bound(const T* a, std::size_t n, T key) {
    const auto lo = last_lanes<Upper, Down>(a, n, key);
    if (!n) return lo;
    const auto live = active(n);
    const auto x = load_tail(a + lo, live), y = broadcast(key);
    const auto cmp = Down != Upper ? below<T>(y, x) : below<T>(x, y);
    return lo + std::popcount(live & (Upper ? ~cmp : cmp));
}

// Both ends of the elements equal to key. They are nearly always in the same register. A
// second search from the start would miss the cache again, so look further only from there.
template<bool Down, class T>
std::pair<std::size_t, std::size_t> equal_bounds(const T* a, std::size_t n, T key) {
    if (!n) return {0, 0};
    std::size_t size = n;
    const auto lo = last_lanes<false, Down>(a, size, key);
    const auto live = active(size);
    const auto x = load_tail(a + lo, live), y = broadcast(key);
    const auto before = Down ? below<T>(y, x) : below<T>(x, y), after = Down ? below<T>(x, y) : below<T>(y, x);
    const auto begin = lo + std::popcount(live & before);
    auto end = lo + std::popcount(live & ~after);
    // In this order, because a short range has nothing after the register.
    if (lo + size < n && end == lo + size) {
        std::size_t step = width<T>;
        while (n - end > step && !(Down ? a[end + step - 1] < key : key < a[end + step - 1])) end += step, step *= 2;
        end += bound<true, Down>(a + end, std::min(step, n - end), key);
    }
    return {begin, end};
}

#endif

#if VIBES_LANES
template<class I, class C>
concept ordered_lanes = lane_range<I> && (sorting::sorts_up<C, std::iter_value_t<I>> ||
                                          sorting::sorts_down<C, std::iter_value_t<I>>);
template<class I, class C>
concept ordered_integers = integer_range<I> && ordered_lanes<I, C>;

// The element type can stand in for the key type if it holds the key exactly
// and the comparison then keeps its meaning. It doesn't if the key type makes
// negative elements large.
template<class V, class K>
concept ordered_key = std::same_as<V, K> ||
    (std::integral<V> && std::integral<K> && !std::same_as<K, bool> && sizeof(K) <= 8 &&
     (std::unsigned_integral<V> || std::signed_integral<std::common_type_t<V, K>>)) ||
    (std::floating_point<V> && (std::same_as<K, float> || std::same_as<K, double> ||
                                (std::integral<K> && sizeof(K) <= 8)));
#endif

#if VIBES_AVX512

// Test each byte against a set of any size at once. The set is a table of 256
// bits. The upper five bits of a byte pick a table byte, the lower three a bit.
#ifdef __AVX512VBMI__
inline constexpr bool has_byte_sets = true;
template<class T>
std::size_t find_byte_of(const T* p, std::size_t n, const T* keys, std::size_t m) {
    alignas(64) std::uint8_t table[64] = {};
    for (std::size_t j = 0; j < m; ++j) {
        const auto key = static_cast<std::uint8_t>(keys[j]);
        table[key >> 3] = static_cast<std::uint8_t>(table[key >> 3] | 1 << (key & 7));
    }
    const auto set = _mm512_load_si512(table);
    const auto powers = _mm512_set1_epi64(static_cast<long long>(0x8040201008040201));
    return first_match<false>(p, n, [&](const __m512i& v, std::size_t) {
        const auto high = _mm512_and_si512(_mm512_srli_epi16(v, 3), _mm512_set1_epi8(31));
        const auto low = _mm512_and_si512(v, _mm512_set1_epi8(7));
        return _mm512_test_epi8_mask(_mm512_permutexvar_epi8(high, set), _mm512_shuffle_epi8(powers, low));
    });
}
#else
inline constexpr bool has_byte_sets = false;
#endif
#endif

} // namespace vibes::detail

namespace vibes {

template<class I, class J>
constexpr I search(I first, I last, J begin, J end) {
#if VIBES_AVX512
    if constexpr (detail::same_lanes<I, J>) {
        if (detail::use_blocks(first, last))
            return first + detail::subsequence<false>(std::to_address(first), last - first,
                                                       std::to_address(begin), end - begin);
    }
#endif
    return std::search(first, last, begin, end);
}

template<class I, class J, class P>
constexpr I search(I first, I last, J begin, J end, P pred) {
    return std::search(first, last, begin, end, pred);
}

template<class I, class Searcher>
constexpr I search(I first, I last, const Searcher& searcher) {
    return std::search(first, last, searcher);
}

template<class I, class J>
constexpr I find_end(I first, I last, J begin, J end) {
#if VIBES_AVX512
    if constexpr (detail::same_lanes<I, J>) {
        if (detail::use_blocks(first, last))
            return first + detail::subsequence<true>(std::to_address(first), last - first,
                                                      std::to_address(begin), end - begin);
    }
#endif
    return std::find_end(first, last, begin, end);
}

template<class I, class J, class P>
constexpr I find_end(I first, I last, J begin, J end, P pred) {
    return std::find_end(first, last, begin, end, pred);
}

template<class I, class J>
constexpr I find_first_of(I first, I last, J begin, J end) {
#if VIBES_AVX512
    if constexpr (detail::same_lanes<I, J>) {
        using T = std::iter_value_t<I>;
        if (begin == end) return last;
#ifdef __AVX512VBMI__
        if constexpr (sizeof(T) == 1) {
            // Building the set pays off for many needles, or for a few in a long range.
            if (detail::use_lanes(first, last) && (end - begin > 8 || (end - begin > 4 && last - first >= 128)))
                return first + detail::find_byte_of(std::to_address(first), last - first,
                                                    std::to_address(begin), end - begin);
        }
#endif
        if (detail::use_lanes(first, last) && end - begin <= 32) {
            const auto* keys = std::to_address(begin);
            const auto m = end - begin;
            return first + detail::first_match<false>(std::to_address(first), last - first,
                [=](__m512i v, std::size_t) {
                    auto mask = detail::matches<T>(v, detail::broadcast(keys[0]));
                    for (int j = 1; j < m; ++j)
                        mask |= detail::matches<T>(v, detail::broadcast(keys[j]));
                    return mask;
                });
        }
    }
#endif
    return std::find_first_of(first, last, begin, end);
}

template<class I, class J, class P>
constexpr I find_first_of(I first, I last, J begin, J end, P pred) {
    return std::find_first_of(first, last, begin, end, pred);
}

template<class I, class Size, class T>
constexpr I search_n(I first, I last, Size count, const T& value) {
    if constexpr (std::integral<Size>) if (count <= 0) return first; // libc++ 22 reads before the range for -1.
#if VIBES_AVX512
    if constexpr (detail::lane_range<I> && std::same_as<T, std::iter_value_t<I>> && std::integral<Size>) {
        if (detail::use_blocks(first, last)) {
            if (static_cast<std::uintmax_t>(count) > static_cast<std::uintmax_t>(last - first)) return last;
            return first + detail::repeated(std::to_address(first), last - first, count, value);
        }
    }
#endif
    return std::search_n(first, last, count, value);
}

template<class I, class Size, class T, class P>
constexpr I search_n(I first, I last, Size count, const T& value, P pred) {
    return std::search_n(first, last, count, value, pred);
}

template<class I, class T, class C = std::less<>>
constexpr I lower_bound(I first, I last, const T& key, C comp = {}) {
#if VIBES_LANES
    if constexpr (detail::ordered_lanes<I, C>) {
        using V = std::iter_value_t<I>;
        if constexpr (detail::ordered_key<V, T>) {
            // A key the element type cannot hold leaves the search to std.
            V same;
            if (!std::is_constant_evaluated() && (VIBES_AVX512 || detail::use_bound<V>(last - first)) && (std::same_as<V, T> || detail::exact_key(key, same))) {
                if constexpr (std::same_as<V, T>) same = key;
                return first + detail::bound<false, detail::sorting::sorts_down<C, V>>(
                    std::to_address(first), last - first, same);
            }
        }
    }
#endif
    return std::lower_bound(first, last, key, comp);
}

template<class I, class T, class C = std::less<>>
constexpr I upper_bound(I first, I last, const T& key, C comp = {}) {
#if VIBES_LANES
    if constexpr (detail::ordered_lanes<I, C>) {
        using V = std::iter_value_t<I>;
        if constexpr (detail::ordered_key<V, T>) {
            // A key the element type cannot hold leaves the search to std.
            V same;
            if (!std::is_constant_evaluated() && (VIBES_AVX512 || detail::use_bound<V>(last - first)) && (std::same_as<V, T> || detail::exact_key(key, same))) {
                if constexpr (std::same_as<V, T>) same = key;
                return first + detail::bound<true, detail::sorting::sorts_down<C, V>>(
                    std::to_address(first), last - first, same);
            }
        }
    }
#endif
    return std::upper_bound(first, last, key, comp);
}

template<class I, class T, class C = std::less<>>
constexpr std::pair<I, I> equal_range(I first, I last, const T& key, C comp = {}) {
#if VIBES_NARROW
#if VIBES_NARROW == 32
    if constexpr (detail::ordered_lanes<I, C>) {
        using V = std::iter_value_t<I>;
        if constexpr (detail::ordered_key<V, T>) {
            V same;
            if (detail::use_lanes(first, last, 8) && last - first <= detail::bounds_end<V> && (std::same_as<V, T> || detail::exact_key(key, same))) {
                if constexpr (std::same_as<V, T>) same = key;
                const auto [lo, hi] = detail::bounds<detail::sorting::sorts_down<C, V>>(std::to_address(first), static_cast<std::size_t>(last - first), same);
                return {first + static_cast<std::iter_difference_t<I>>(lo), first + static_cast<std::iter_difference_t<I>>(hi)};
            }
        }
    }
#endif
    // Two searches do the first steps twice.
    return std::equal_range(first, last, key, comp);
#else
#if VIBES_AVX512
    if constexpr (detail::ordered_lanes<I, C> && detail::ordered_key<std::iter_value_t<I>, T>) {
        using V = std::iter_value_t<I>;
        V same;
        if (detail::use_lanes(first, last, detail::bounds_start) && (std::same_as<V, T> || detail::exact_key(key, same))) {
            if constexpr (std::same_as<V, T>) same = key;
            constexpr bool down = detail::sorting::sorts_down<C, V>;
            const auto* a = std::to_address(first);
            const auto [lo, hi] = detail::equal_bounds<down>(a, static_cast<std::size_t>(last - first), same);
            return {first + lo, first + hi};
        }
    }
#endif
    return std::equal_range(first, last, key, comp);
#endif
}

template<class I, class T, class C = std::less<>>
constexpr bool binary_search(I first, I last, const T& key, C comp = {}) {
    auto pos = vibes::lower_bound(first, last, key, comp);
    return pos != last && !comp(key, *pos);
}

} // namespace vibes
