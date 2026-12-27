#pragma once

#include "sort_simd.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <concepts>
#include <cstring>
#include <functional>
#include <iterator>
#include <limits>
#include <type_traits>
#include <utility>

// Vectorised quicksort after Blacher, Giesen, Sanders and Wassenberg, "Vectorized
// and performance-portable Quicksort" (vqsort), https://arxiv.org/abs/2205.05982.
// Written from the paper for AVX-512 only. Section numbers below refer to it.

namespace vibes::detail::sorting {

template<class C, class T>
inline constexpr bool sorts_up = std::same_as<C, std::less<>> || std::same_as<C, std::less<T>> ||
                                 std::same_as<C, std::ranges::less>;
template<class C, class T>
inline constexpr bool sorts_down = std::same_as<C, std::greater<>> || std::same_as<C, std::greater<T>> ||
                                   std::same_as<C, std::ranges::greater>;

#if VIBES_SORT_AVX512

template<class I, class C, class T = std::iter_value_t<I>>
concept vector_sortable = std::contiguous_iterator<I> &&
    std::same_as<std::iter_reference_t<I>, T&> && !std::is_volatile_v<T> &&
    ((std::integral<T> && !std::same_as<T, bool> && sizeof(T) >= 2 && sizeof(T) <= 8) ||
     std::same_as<T, float> || std::same_as<T, double>) &&
    can_compress<T> && (sorts_up<C, T> || sorts_down<C, T>);

template<class T>
__m512i splat(T x) {
    if constexpr (std::same_as<T, float>) return _mm512_castps_si512(_mm512_set1_ps(x));
    else if constexpr (std::same_as<T, double>) return _mm512_castpd_si512(_mm512_set1_pd(x));
    else return broadcast(x);
}

// Lanes with a set bit in 'mask', moved to the front in order.
template<class T>
__m512i compress(__m512i v, bits mask) {
    if constexpr (sizeof(T) == 8) return _mm512_maskz_compress_epi64(static_cast<__mmask8>(mask), v);
    else if constexpr (sizeof(T) == 4) return _mm512_maskz_compress_epi32(static_cast<__mmask16>(mask), v);
#ifdef __AVX512VBMI2__
    else return _mm512_maskz_compress_epi16(static_cast<__mmask32>(mask), v);
#endif
}

// The sort order, section 2.4. All keys travel as __m512i and only comparisons
// look at the type. The float instructions return their second operand when both
// are equal or one is NaN, so 'exchange' keeps both of two zeros of different sign.
template<class T, bool Down>
struct order {
    using key = T;
    static constexpr std::size_t lanes = width<T>;

    static constexpr T last_value() {
        using lim = std::numeric_limits<T>;
        if constexpr (lim::has_infinity) return Down ? -lim::infinity() : lim::infinity();
        else return Down ? lim::min() : lim::max();
    }
    static bool before(T a, T b) { return Down ? b < a : a < b; }

    template<bool Max>
    static __m512i pick(__m512i a, __m512i b) {
        if constexpr (std::same_as<T, float>) {
            const auto x = _mm512_castsi512_ps(a), y = _mm512_castsi512_ps(b);
            return _mm512_castps_si512(Max ? _mm512_max_ps(x, y) : _mm512_min_ps(x, y));
        } else if constexpr (std::same_as<T, double>) {
            const auto x = _mm512_castsi512_pd(a), y = _mm512_castsi512_pd(b);
            return _mm512_castpd_si512(Max ? _mm512_max_pd(x, y) : _mm512_min_pd(x, y));
        } else {
            return extreme<Max, T>(a, b);
        }
    }
    static __m512i first(__m512i a, __m512i b) { return pick<Down>(a, b); }
    static __m512i last(__m512i a, __m512i b) { return pick<!Down>(a, b); }

    // Lanes of v that belong strictly after the pivot.
    static bits after(__m512i v, __m512i pivot) {
        const auto low = Down ? v : pivot, high = Down ? pivot : v;
        if constexpr (std::same_as<T, float>)
            return _mm512_cmp_ps_mask(_mm512_castsi512_ps(low), _mm512_castsi512_ps(high), _CMP_LT_OQ);
        else if constexpr (std::same_as<T, double>)
            return _mm512_cmp_pd_mask(_mm512_castsi512_pd(low), _mm512_castsi512_pd(high), _CMP_LT_OQ);
        else return below<T>(low, high);
    }

    static void exchange(__m512i& a, __m512i& b) {
        const auto low = first(a, b);
        b = last(b, a);
        a = low;
    }
};

// ---- Base case: sorting networks, sections 2.3 and 3 ----

// Move lane i ^ X to lane i. X = 2^k - 1 reverses blocks of 2^k lanes, and
// X = 2^k swaps neighbouring blocks of 2^k lanes.
template<class T, std::size_t X>
__m512i swap_lanes(__m512i v) {
    using index = std::conditional_t<sizeof(T) == 2, std::uint16_t,
                  std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>;
    alignas(64) static constexpr auto table = [] {
        std::array<index, width<T>> a{};
        for (std::size_t i = 0; i < a.size(); ++i) a[i] = static_cast<index>(i ^ X);
        return a;
    }();
    const auto at = _mm512_load_si512(table.data());
    if constexpr (sizeof(T) == 2) return _mm512_permutexvar_epi16(at, v);
    else if constexpr (sizeof(T) == 4) return _mm512_permutexvar_epi32(at, v);
    else return _mm512_permutexvar_epi64(at, v);
}

// Compare lane i with lane i ^ X of the same vector. Lanes with bit 'High' set in
// their index keep the later key.
template<class O, std::size_t X, std::size_t High>
__m512i exchange_lanes(__m512i v) {
    using T = typename O::key;
    constexpr bits mask = [] {
        bits m = 0;
        for (std::size_t i = 0; i < O::lanes; ++i) m |= bits{(i & High) != 0} << i;
        return m;
    }();
    const auto other = swap_lanes<T, X>(v);
    const auto low = O::first(v, other), high = O::last(v, other);
    if constexpr (sizeof(T) == 2) return _mm512_mask_blend_epi16(static_cast<__mmask32>(mask), low, high);
    else if constexpr (sizeof(T) == 4) return _mm512_mask_blend_epi32(static_cast<__mmask16>(mask), low, high);
    else return _mm512_mask_blend_epi64(static_cast<__mmask8>(mask), low, high);
}

inline constexpr std::size_t rows = 16;

// Green's 60 comparators for 16 inputs.
inline constexpr std::pair<unsigned char, unsigned char> green[] = {
    {0, 1}, {2, 3}, {4, 5}, {6, 7}, {8, 9}, {10, 11}, {12, 13}, {14, 15},
    {0, 2}, {1, 3}, {4, 6}, {5, 7}, {8, 10}, {9, 11}, {12, 14}, {13, 15},
    {0, 4}, {1, 5}, {2, 6}, {3, 7}, {8, 12}, {9, 13}, {10, 14}, {11, 15},
    {0, 8}, {1, 9}, {2, 10}, {3, 11}, {4, 12}, {5, 13}, {6, 14}, {7, 15},
    {5, 10}, {6, 9}, {3, 12}, {7, 11}, {13, 14}, {4, 8}, {1, 2},
    {1, 4}, {7, 13}, {2, 8}, {11, 14},
    {2, 4}, {5, 6}, {9, 10}, {11, 13}, {3, 8}, {7, 12},
    {6, 8}, {10, 12}, {3, 5}, {7, 9},
    {3, 4}, {5, 6}, {7, 8}, {9, 10}, {11, 12},
    {6, 7}, {8, 9}};

template<class O>
void sort_columns(__m512i (&row)[rows]) {
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        (O::exchange(row[green[I].first], row[green[I].second]), ...);
    }(std::make_index_sequence<std::size(green)>{});
}

// The bitonic merge steps that compare keys in different rows. Reversing one row
// of each pair lines its keys up with their partners, so nothing is transposed.
template<class O, std::size_t C, std::size_t Group = rows>
void merge_rows(__m512i (&row)[rows]) {
    for (std::size_t g = 0; g < rows; g += Group) {
        for (std::size_t r = 0; r < Group / 2; ++r) {
            auto& high = row[g + Group - 1 - r];
            high = swap_lanes<typename O::key, C - 1>(high);
            O::exchange(row[g + r], high);
        }
    }
    if constexpr (Group > 2) merge_rows<O, C, Group / 2>(row);
}

// The remaining steps compare keys within a row, at half the distance each time.
template<class O, std::size_t D>
__m512i merge_lanes(__m512i v) {
    if constexpr (D == 0) return v;
    else return merge_lanes<O, D / 2>(exchange_lanes<O, D, D>(v));
}

// Blocks of C / 2 columns are sorted in row-major order. Merge neighbours.
template<class O, std::size_t C>
void merge_columns(__m512i (&row)[rows]) {
    if constexpr (C > 2) merge_columns<O, C / 2>(row);
    merge_rows<O, C>(row);
    for (auto& v : row) v = merge_lanes<O, C / 4>(exchange_lanes<O, C - 1, C / 2>(v));
}

// Sort 16 rows of C keys in place. Rows narrower than a vector are read and
// written as full vectors. Writing them in order repairs the lanes that spill
// into the next row, and the last row spills into the padding of the buffer.
template<class O, std::size_t C>
void sort_matrix(typename O::key* buffer) {
    __m512i row[rows];
    for (std::size_t r = 0; r < rows; ++r) row[r] = _mm512_loadu_si512(buffer + r * C);
    sort_columns<O>(row);
    if constexpr (C > 1) merge_columns<O, C>(row);
    for (std::size_t r = 0; r < rows; ++r) _mm512_storeu_si512(buffer + r * C, row[r]);
}

template<class T>
inline constexpr std::size_t base_size = rows * std::min<std::size_t>(16, width<T>);

template<class T>
inline constexpr std::size_t buffer_size = base_size<T> + width<T>;

template<class O>
void sort_base(typename O::key* keys, std::size_t n, typename O::key* buffer) {
    using T = typename O::key;
    if (n < 2) return;
    const auto columns = std::bit_ceil((n + rows - 1) / rows);
    std::memcpy(buffer, keys, n * sizeof(T));
    std::fill(buffer + n, buffer + rows * columns, O::last_value());
    switch (columns) {
    case 1: sort_matrix<O, 1>(buffer); break;
    case 2: sort_matrix<O, 2>(buffer); break;
    case 4: sort_matrix<O, 4>(buffer); break;
    case 8: sort_matrix<O, 8>(buffer); break;
    default: if constexpr (O::lanes >= 16) sort_matrix<O, 16>(buffer);
    }
    std::memcpy(keys, buffer, n * sizeof(T));
}

// ---- Pivot sampling, section 2.2 ----

// SFC64. The seed is fixed, so equal inputs take equal time. An adversary who
// knows it can force the heapsort fallback but not quadratic time.
struct random_bits {
    std::uint64_t a = 0x9e3779b97f4a7c15, b = 0xbf58476d1ce4e5b9, c = 0x94d049bb133111eb, count = 1;
    std::uint64_t operator()() {
        const auto result = a + b + count++;
        a = b ^ (b >> 11);
        b = c + (c << 3);
        c = std::rotl(c, 24) + result;
        return result;
    }
};

template<class O>
__m512i median(__m512i a, __m512i b, __m512i c) {
    const auto low = O::first(a, c), high = O::last(c, a);
    return O::first(O::last(low, b), high);
}

// Median of medians over nine cache lines at random positions. Every lane works
// on its own sample until one vector is left.
template<class O>
typename O::key choose_pivot(const typename O::key* keys, std::size_t n, random_bits& random) {
    using T = typename O::key;
    const auto chunks = std::min<std::uint64_t>(n / O::lanes, std::numeric_limits<std::uint32_t>::max());
    std::uint64_t pool = 0;
    const auto chunk = [&](int i) {
        pool = i % 2 ? pool >> 32 : random();
        return _mm512_loadu_si512(keys + ((pool & 0xffffffff) * chunks >> 32) * O::lanes);
    };
    __m512i m[3];
    for (int i = 0; i < 3; ++i) {
        const auto a = chunk(3 * i), b = chunk(3 * i + 1), c = chunk(3 * i + 2);
        m[i] = median<O>(a, b, c);
    }
    alignas(64) T sample[O::lanes];
    _mm512_store_si512(sample, median<O>(m[0], m[1], m[2]));
    for (auto left = O::lanes; left >= 3; left /= 3) {
        for (std::size_t i = 0; i < left / 3; ++i) {
            T a = sample[3 * i], b = sample[3 * i + 1], c = sample[3 * i + 2];
            if (O::before(c, a)) std::swap(a, c);
            sample[i] = O::before(b, a) ? a : O::before(c, b) ? c : b;
        }
    }
    return sample[0];
}

// ---- Partition, section 2.1 ----

// Move keys that belong after the pivot behind all others and return how many
// stay in front. Needs n > base_size, which leaves two unrolled steps of input.
template<class O>
std::size_t partition(typename O::key* keys, std::size_t n, typename O::key pivot_key,
                      typename O::key* buffer) {
    using T = typename O::key;
    constexpr auto w = O::lanes, step = 4 * w;
    static_assert(base_size<T> >= 2 * step && buffer_size<T> >= step + w);
    const auto pivot = splat(pivot_key);
    T* left = keys;
    T* right = keys + n;

    // Reduce the input to a multiple of the unrolled step. The surplus leaves its
    // later keys in the buffer. Unread keys from the far end fill the hole, and
    // the buffered keys take their place.
    if (const auto surplus = n % step) {
        std::size_t held = 0;
        for (std::size_t i = 0; i < surplus; i += w) {
            const auto live = active(std::min(w, surplus - i));
            const auto v = load_tail(keys + i, live);
            const auto after = O::after(v, pivot) & live, stay = live & ~after;
            const auto count = std::popcount(stay);
            masked_store(left, (bits{1} << count) - 1, compress<T>(v, stay));
            left += count;
            _mm512_storeu_si512(buffer + held, compress<T>(v, after));
            held += static_cast<std::size_t>(std::popcount(after));
        }
        right -= held;
        std::memcpy(left, right, held * sizeof(T));
        std::memcpy(right, buffer, held * sizeof(T));
    }

    // Keys between left and right are neither final nor all unread. The free space
    // on the two sides always adds up to the 2 * step keys held in registers.
    // Reading from the side with less leaves at least one step free on both.
    const auto split = [&](const __m512i& v) {
        const auto after = O::after(v, pivot);
        const auto count = static_cast<std::size_t>(std::popcount(after));
        _mm512_storeu_si512(left, compress<T>(v, ~after));
        left += w - count;
        right -= count;
        // An empty store still costs hundreds of cycles if it reaches into a page
        // without a mapping, and 'right' may stay at the end of the array.
        if (count) masked_store(right, (bits{1} << count) - 1, compress<T>(v, after));
    };
    const auto load = [](const T* p, __m512i (&v)[4]) {
        for (std::size_t i = 0; i < 4; ++i) v[i] = _mm512_loadu_si512(p + i * w);
    };
    __m512i head[4], tail[4], v[4];
    load(left, head);
    load(right - step, tail);
    const T* unread = left + step;
    const T* unread_end = right - step;
    while (unread != unread_end) {
        if (unread - left <= right - unread_end) {
            load(unread, v);
            unread += step;
        } else {
            unread_end -= step;
            load(unread_end, v);
        }
        split(v[0]); split(v[1]); split(v[2]); split(v[3]);
    }
    for (const auto& x : head) split(x);
    for (const auto& x : tail) split(x);
    return static_cast<std::size_t>(left - keys);
}

// ---- Recursion, algorithm 1 ----

template<class O>
std::pair<typename O::key, typename O::key> scan_bounds(const typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    auto low = _mm512_loadu_si512(keys + n - O::lanes), high = low;
    for (std::size_t i = 0; n - i >= O::lanes; i += O::lanes) {
        const auto v = _mm512_loadu_si512(keys + i);
        low = O::first(low, v);
        high = O::last(high, v);
    }
    alignas(64) T a[O::lanes], b[O::lanes];
    _mm512_store_si512(a, low);
    _mm512_store_si512(b, high);
    return {*std::min_element(a, a + O::lanes, O::before), *std::max_element(b, b + O::lanes, O::before)};
}

// Needs n > base_size.
template<class O>
void quicksort(typename O::key* keys, std::size_t n, int depth, typename O::key* buffer, random_bits& random) {
    using T = typename O::key;
    auto pivot = choose_pivot<O>(keys, n, random);
    for (;;) {
        if (depth-- <= 0) {
            std::make_heap(keys, keys + n, O::before);
            std::sort_heap(keys, keys + n, O::before);
            return;
        }
        const auto front = partition<O>(keys, n, pivot, buffer);
        if (front == n) {
            // The pivot was the last key in sort order, perhaps the only one.
            const auto [low, high] = scan_bounds<O>(keys, n);
            if (!O::before(low, high)) return;
            pivot = low;
            continue;
        }
        if (front <= base_size<T>) sort_base<O>(keys, front, buffer);
        else quicksort<O>(keys, front, depth, buffer, random);
        keys += front;
        n -= front;
        if (n <= base_size<T>) return sort_base<O>(keys, n, buffer);
        pivot = choose_pivot<O>(keys, n, random);
    }
}

template<class O>
void vector_sort(typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    alignas(64) T buffer[buffer_size<T>];
    if (n <= base_size<T>) return sort_base<O>(keys, n, buffer);
    random_bits random;
    quicksort<O>(keys, n, 2 * static_cast<int>(std::bit_width(n) - 1) + 4, buffer, random);
}

#endif // VIBES_SORT_AVX512
} // namespace vibes::detail::sorting
