#pragma once

#include "search.hpp"

#include <utility>

namespace vibes::detail {

template<class T>
constexpr bool is_number(T x) { return x == x; }

#if VIBES_AVX512

// Update the running extreme with a vector of new elements. If either lane is
// NaN, or both are zeros, the packed operations return their second operand.
// With the running value there, NaN never enters, just as x < best is false.
template<bool Max, class T>
__m512i improve(__m512i best, __m512i x) {
    return sorting::order<T, false>::template pick<Max>(x, best);
}

// The smaller, or with Max the larger, of 64-bit integers in shorter vectors.
template<bool Max, class T>
__m256i narrow_pick(__m256i a, __m256i b) {
    if constexpr (std::is_signed_v<T>) return Max ? _mm256_max_epi64(a, b) : _mm256_min_epi64(a, b);
    else return Max ? _mm256_max_epu64(a, b) : _mm256_min_epu64(a, b);
}
template<bool Max, class T>
__m128i narrow_pick(__m128i a, __m128i b) {
    if constexpr (std::is_signed_v<T>) return Max ? _mm_max_epi64(a, b) : _mm_min_epi64(a, b);
    else return Max ? _mm_max_epu64(a, b) : _mm_min_epu64(a, b);
}

// Copy the extreme lane into every lane. Staying in vector registers avoids a
// round trip through a general register before the comparisons that follow.
template<bool Max, class T>
__m512i spread_extreme(__m512i x) {
    x = improve<Max, T>(x, _mm512_shuffle_i64x2(x, x, 0x4e));
    x = improve<Max, T>(x, _mm512_shuffle_i64x2(x, x, 0xb1));
    x = improve<Max, T>(x, _mm512_shuffle_epi32(x, _MM_PERM_BADC));
    if constexpr (sizeof(T) <= 4) x = improve<Max, T>(x, _mm512_shuffle_epi32(x, _MM_PERM_CDAB));
    if constexpr (sizeof(T) <= 2) x = improve<Max, T>(x, _mm512_rol_epi32(x, 16));
    if constexpr (sizeof(T) == 1)
        x = improve<Max, T>(x, _mm512_or_si512(_mm512_slli_epi16(x, 8), _mm512_srli_epi16(x, 8)));
    return x;
}

template<class T>
T first_lane(__m512i x) {
    T out;
    const auto low = _mm512_castsi512_si128(x);
    std::memcpy(&out, &low, sizeof(T));
    return out;
}

// Extreme of each lane over at least one full vector, starting from 'a', which
// must hold a number in every lane. Four independent chains hide the latency of
// min and max. Repeating an element cannot change the result, so the tail is
// one full load that overlaps earlier elements.
template<bool Max, class T>
__m512i extreme_lanes(const T* p, std::size_t n, __m512i a) {
    constexpr auto w = width<T>;
    const auto load = [p](std::size_t i) { return _mm512_loadu_si512(p + i); };
    std::size_t i = 0;
    if (n >= 4 * w) {
        auto b = a, c = a, d = a;
        for (; n - i >= 4 * w; i += 4 * w) {
            a = improve<Max, T>(a, load(i));
            b = improve<Max, T>(b, load(i + w));
            c = improve<Max, T>(c, load(i + 2 * w));
            d = improve<Max, T>(d, load(i + 3 * w));
        }
        a = improve<Max, T>(improve<Max, T>(a, b), improve<Max, T>(c, d));
    }
    for (; n - i >= w; i += w) a = improve<Max, T>(a, load(i));
    return i == n ? a : improve<Max, T>(a, load(n - w));
}

template<bool Max, class T>
std::pair<T, T> extreme_values(const T* p, std::size_t n) {
    constexpr auto w = width<T>;
    const auto start = broadcast(p[0]);
    // The last vector first, so a partial one needs no padding value.
    const auto last = _mm512_loadu_si512(p + n - w);
    auto x = improve<Max, T>(start, last), y = improve<!Max, T>(start, last);
    std::size_t i = 0;
    if (n >= 4 * w) {
        auto x2 = x, y2 = y;
        for (; n - i >= 4 * w; i += 4 * w) {
            const auto a = _mm512_loadu_si512(p + i), b = _mm512_loadu_si512(p + i + w),
                       c = _mm512_loadu_si512(p + i + 2 * w), d = _mm512_loadu_si512(p + i + 3 * w);
            x = improve<Max, T>(improve<Max, T>(x, a), b);
            y = improve<!Max, T>(improve<!Max, T>(y, a), b);
            x2 = improve<Max, T>(improve<Max, T>(x2, c), d);
            y2 = improve<!Max, T>(improve<!Max, T>(y2, c), d);
        }
        x = improve<Max, T>(x, x2);
        y = improve<!Max, T>(y, y2);
    }
    for (; i + w < n; i += w) {
        const auto v = _mm512_loadu_si512(p + i);
        x = improve<Max, T>(x, v);
        y = improve<!Max, T>(y, v);
    }
    return {first_lane<T>(spread_extreme<Max, T>(x)), first_lane<T>(spread_extreme<!Max, T>(y))};
}

// Position of a value known to be present, given in every lane of 'value'.
template<class T>
std::size_t position(const T* p, std::size_t n, __m512i value) {
    return first_match<false>(p, n, [&](const __m512i& x, std::size_t) { return matches<T>(x, value); });
}

// Long enough that the check after each block costs little, and short enough
// that the position search stays within the L1 cache.
template<class T>
inline constexpr std::size_t extreme_block = 8192 / sizeof(T);

// A long range is read once. A check after each block notes where the extreme
// last improved. Only a strictly better value counts, so the earliest tie wins
// and the position search stays in that block.
template<bool Max, class T>
std::size_t extreme_index_long(const T* p, std::size_t n) {
    constexpr auto w = width<T>, block = extreme_block<T>;
    auto best = broadcast(p[0]);
    std::size_t at = 0, length = w;
    const auto check = [&](__m512i lanes, std::size_t i, std::size_t size) {
        if (Max ? below<T>(best, lanes) : below<T>(lanes, best)) {
            best = spread_extreme<Max, T>(lanes);
            at = i;
            length = size;
        }
    };
    // The first vector covers the elements before the next cache line.
    check(improve<Max, T>(best, _mm512_loadu_si512(p)), 0, w);
    const auto address = reinterpret_cast<std::uintptr_t>(p);
    std::size_t i = ((64 - address) & 63) / sizeof(T);
    for (; n - i >= block; i += block) check(extreme_lanes<Max>(p + i, block, best), i, block);
    if (i != n) {
        // Read back over earlier elements if less than one vector is left.
        i = std::min(i, n - w);
        check(extreme_lanes<Max>(p + i, n - i, best), i, n - i);
    }
    return at + position(p + at, length, best);
}

// Up to 64 elements, one bit each. A search that stops at the first vector with
// the answer would branch on where that is, and a short input cannot repay a
// wrong guess. Compare every vector and look at the bits once instead.
template<class T>
bits short_matches(const T* p, std::size_t n, __m512i value) {
    bits found = 0;
    for (std::size_t i = 0; i < n; i += width<T>) {
        const auto live = active(std::min(n - i, width<T>));
        found |= (matches<T>(load_tail(p + i, live), value) & live) << i;
    }
    return found;
}

template<bool Max, class T>
__m512i short_extreme(const T* p, std::size_t n) {
    const auto start = broadcast(p[0]);
    auto best = start;
    for (std::size_t i = 0; i < n; i += width<T>) best = improve<Max, T>(best, load_up_to(p + i, n - i, start));
    return spread_extreme<Max, T>(best);
}

// Index of the first smallest, or with Max the first largest, element.
template<bool Max, class T>
std::size_t extreme_index(const T* p, std::size_t n) {
    if (!is_number(p[0])) return 0;
    if (n <= 64) return std::countr_zero(short_matches(p, n, short_extreme<Max>(p, n)));
    if (n >= 2 * extreme_block<T>) return extreme_index_long<Max>(p, n);
    return position(p, n, spread_extreme<Max, T>(extreme_lanes<Max>(p, n, broadcast(p[0]))));
}

// First smallest and last largest of 8 to 16 integers of 32 bits. With its position below it,
// each element is a 64-bit key, and the extreme keys hold the answer. The two halves may overlap.
template<bool Down, class T>
std::pair<std::size_t, std::size_t> extreme_indices_of_keys(const T* p, std::size_t n) {
    using key = std::conditional_t<std::is_signed_v<T>, std::int64_t, std::uint64_t>;
    constexpr std::uint32_t flip = Down ? ~std::uint32_t{0} : 0; // Then the largest key is the first of its value.
    const auto keys = [p](std::size_t i) {
        const auto x = _mm512_cvtepu32_epi64(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(p + i)));
        const auto at = _mm512_add_epi64(_mm512_setr_epi64(0, 1, 2, 3, 4, 5, 6, 7), _mm512_set1_epi64(static_cast<long long>(i)));
        return _mm512_or_si512(_mm512_slli_epi64(x, 32), _mm512_xor_si512(at, _mm512_set1_epi64(flip)));
    };
    const auto place = [](__m512i x, auto max) {
        const auto y = narrow_pick<max, key>(_mm512_castsi512_si256(x), _mm512_extracti64x4_epi64(x, 1));
        const auto z = narrow_pick<max, key>(_mm256_castsi256_si128(y), _mm256_extracti128_si256(y, 1));
        return static_cast<std::uint32_t>(_mm_cvtsi128_si32(narrow_pick<max, key>(z, _mm_unpackhi_epi64(z, z)))) ^ flip;
    };
    const auto a = keys(0), b = keys(n - 8);
    return {place(improve<Down, key>(a, b), std::bool_constant<Down>{}), place(improve<!Down, key>(a, b), std::bool_constant<!Down>{})};
}

// The same for 8 to 64 elements of any type. It has no loop to choose for one or two vectors, as the last
// one overlaps the one before it.
template<bool Down, class T>
VIBES_SORT_APART std::pair<std::size_t, std::size_t> extreme_indices_short(const T* p, std::size_t n) {
    constexpr auto w = width<T>;
    if constexpr (std::integral<T> && sizeof(T) == 4) if (n <= w) return extreme_indices_of_keys<Down>(p, n);
    const auto start = broadcast(p[0]);
    if (n < w) {
        const auto live = active(n);
        const auto x = load_up_to(p, n, start);
        const bits lo = live & matches<T>(x, spread_extreme<Down, T>(improve<Down, T>(start, x)));
        const bits hi = live & matches<T>(x, spread_extreme<!Down, T>(improve<!Down, T>(start, x)));
        return {std::countr_zero(lo), 63 - std::countl_zero(hi)};
    }
    const auto last = _mm512_loadu_si512(p + n - w);
    auto x = improve<Down, T>(start, last), y = improve<!Down, T>(start, last);
    for (std::size_t i = 0; i + w < n; i += w) {
        const auto v = _mm512_loadu_si512(p + i);
        x = improve<Down, T>(x, v);
        y = improve<!Down, T>(y, v);
    }
    x = spread_extreme<Down, T>(x);
    y = spread_extreme<!Down, T>(y);
    bits lo = matches<T>(last, x) << (n - w), hi = matches<T>(last, y) << (n - w);
    for (std::size_t i = 0; i + w < n; i += w) {
        const auto v = _mm512_loadu_si512(p + i);
        lo |= matches<T>(v, x) << i;
        hi |= matches<T>(v, y) << i;
    }
    return {std::countr_zero(lo), 63 - std::countl_zero(hi)};
}

template<class T>
std::size_t last_equal(const T* p, std::size_t n, T value) {
    const auto needle = broadcast(value);
    std::size_t i = n;
    while (i >= width<T>) {
        i -= width<T>;
        const bits hits = matches<T>(_mm512_loadu_si512(p + i), needle);
        if (hits) return i + 63 - std::countl_zero(hits);
    }
    if (i) {
        const auto live = active(i);
        const bits hits = live & matches<T>(load_tail(p, live), needle);
        if (hits) return 63 - std::countl_zero(hits);
    }
    return n;
}

// The same for more than 64. In a function of its own, so that short ranges don't pay for its frame.
template<bool Down, class T>
VIBES_SORT_APART std::pair<std::size_t, std::size_t> extreme_indices_far(const T* p, std::size_t n) {
    const auto [lo, hi] = extreme_values<Down>(p, n);
    return {scan<false>(p, n, equal_to{lo}), last_equal(p, n, hi)};
}

// Lanes that compare unequal and are not NaN.
template<class T>
bits ordered_unequal(__m512i a, __m512i b) {
    if constexpr (std::same_as<T, float>)
        return _mm512_cmp_ps_mask(_mm512_castsi512_ps(a), _mm512_castsi512_ps(b), _CMP_NEQ_OQ);
    else if constexpr (std::same_as<T, double>)
        return _mm512_cmp_pd_mask(_mm512_castsi512_pd(a), _mm512_castsi512_pd(b), _CMP_NEQ_OQ);
    else return matches<T>(a, b) ^ active(width<T>);
}

template<class T>
std::size_t first_ordered_difference(const T* a, const T* b, std::size_t n) {
    return first_match<false>(a, n, [=](const __m512i& x, std::size_t i) {
        const auto y = n - i >= width<T> ? _mm512_loadu_si512(b + i) : load_tail(b + i, active(n - i));
        return ordered_unequal<T>(x, y);
    });
}

#endif
} // namespace vibes::detail
