#pragma once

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

// Binary search down to one register. Only the live lanes of the last
// partition participate, including when its last element equals the key.
template<bool Upper, bool Down, class T>
std::size_t bound(const T* a, std::size_t n, T key) {
    std::size_t lo = 0;
    while (n > width<T>) {
        const auto half = n / 2;
        const auto x = a[lo + half];
        const bool before = Down ? key < x : x < key;
        if (before || (Upper && x == key)) {
            lo += half + 1;
            n -= half + 1;
        } else n = half;
    }
    if (!n) return lo;
    const auto live = active(n);
    const auto x = load_tail(a + lo, live), y = broadcast(key);
    const auto cmp = Down != Upper ? below<T>(y, x) : below<T>(x, y);
    return lo + std::popcount(live & (Upper ? ~cmp : cmp));
}

template<class I, class C>
concept ordered_integers = integer_range<I> && (sorting::sorts_up<C, std::iter_value_t<I>> ||
                                                sorting::sorts_down<C, std::iter_value_t<I>>);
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
        if (detail::use_blocks(first, last) && end - begin <= 8) {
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
#if VIBES_AVX512
    if constexpr (detail::lane_range<I> && std::same_as<T, std::iter_value_t<I>> && std::integral<Size>) {
        if (count <= 0) return first;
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
#if VIBES_AVX512
    if constexpr (detail::ordered_integers<I, C> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last))
            return first + detail::bound<false, detail::sorting::sorts_down<C, T>>(
                std::to_address(first), last - first, key);
    }
#endif
    return std::lower_bound(first, last, key, comp);
}

template<class I, class T, class C = std::less<>>
constexpr I upper_bound(I first, I last, const T& key, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::ordered_integers<I, C> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last))
            return first + detail::bound<true, detail::sorting::sorts_down<C, T>>(
                std::to_address(first), last - first, key);
    }
#endif
    return std::upper_bound(first, last, key, comp);
}

template<class I, class T, class C = std::less<>>
constexpr std::pair<I, I> equal_range(I first, I last, const T& key, C comp = {}) {
    auto lo = vibes::lower_bound(first, last, key, comp);
    return {lo, vibes::upper_bound(lo, last, key, comp)};
}

template<class I, class T, class C = std::less<>>
constexpr bool binary_search(I first, I last, const T& key, C comp = {}) {
    auto pos = vibes::lower_bound(first, last, key, comp);
    return pos != last && !comp(key, *pos);
}

} // namespace vibes
