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

    // The same on a small register, for sorting a few keys one by one.
    template<bool Max>
    static __m128i pick(__m128i a, __m128i b) {
        if constexpr (std::same_as<T, float>) {
            const auto x = _mm_castsi128_ps(a), y = _mm_castsi128_ps(b);
            return _mm_castps_si128(Max ? _mm_max_ps(x, y) : _mm_min_ps(x, y));
        } else if constexpr (std::same_as<T, double>) {
            const auto x = _mm_castsi128_pd(a), y = _mm_castsi128_pd(b);
            return _mm_castpd_si128(Max ? _mm_max_pd(x, y) : _mm_min_pd(x, y));
        } else {
            return extreme<Max, T>(a, b);
        }
    }
    static void exchange(__m128i& a, __m128i& b) {
        const auto low = pick<Down>(a, b);
        b = pick<!Down>(b, a);
        a = low;
    }
};

// ---- Base case: sorting networks, sections 2.3 and 3 ----
//
// The paper always sorts 16 rows and pads short inputs to fit. That makes 2 keys as
// slow as 16, so here the grid has only as many rows as the keys need, and up to 8
// keys skip it. Nothing below touches memory outside the keys, not even with a masked
// load or store. Those are slow if the masked part has no page yet, or belongs to a
// neighbouring array that was just written.

template<class T>
using lane_index = std::conditional_t<sizeof(T) == 2, std::uint16_t,
                   std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>;

// Lane i takes lane at[i] of v if bit i is set in 'mask', else lane i of 'other'.
template<class T>
__m512i pick_lanes(__m512i other, bits mask, __m512i at, __m512i v) {
    if constexpr (sizeof(T) == 2) return _mm512_mask_permutexvar_epi16(other, static_cast<__mmask32>(mask), at, v);
    else if constexpr (sizeof(T) == 4) return _mm512_mask_permutexvar_epi32(other, static_cast<__mmask16>(mask), at, v);
    else return _mm512_mask_permutexvar_epi64(other, static_cast<__mmask8>(mask), at, v);
}

// Lane i takes lane at[i] of the lanes of a followed by those of b.
template<class T>
__m512i pick_lanes2(__m512i a, __m512i at, __m512i b) {
    if constexpr (sizeof(T) == 2) return _mm512_permutex2var_epi16(a, at, b);
    else if constexpr (sizeof(T) == 4) return _mm512_permutex2var_epi32(a, at, b);
    else return _mm512_permutex2var_epi64(a, at, b);
}

template<class T>
__m512i add_where(__m512i v, bits mask, std::size_t x) {
    if constexpr (sizeof(T) == 2) return _mm512_mask_add_epi16(v, static_cast<__mmask32>(mask), v, _mm512_set1_epi16(static_cast<short>(x)));
    else return _mm512_mask_add_epi32(v, static_cast<__mmask16>(mask), v, _mm512_set1_epi32(static_cast<int>(x)));
}

// Move lane i ^ X to lane i. X = 2^k - 1 reverses blocks of 2^k lanes, and
// X = 2^k swaps neighbouring blocks of 2^k lanes.
template<class T, std::size_t X>
__m512i swap_lanes(__m512i v) {
    // Within 16 bytes there are shuffles with less latency.
    if constexpr (sizeof(T) == 8 && X == 1) return _mm512_shuffle_epi32(v, _MM_PERM_BADC);
    if constexpr (sizeof(T) == 4 && X == 1) return _mm512_shuffle_epi32(v, _MM_PERM_CDAB);
    if constexpr (sizeof(T) == 4 && X == 2) return _mm512_shuffle_epi32(v, _MM_PERM_BADC);
    if constexpr (sizeof(T) == 4 && X == 3) return _mm512_shuffle_epi32(v, _MM_PERM_ABCD);
    if constexpr (sizeof(T) == 2 && X == 1) return _mm512_rol_epi32(v, 16);
    if constexpr (sizeof(T) == 2 && X == 2) return _mm512_shuffle_epi32(v, _MM_PERM_CDAB);
    if constexpr (sizeof(T) == 2 && X == 4) return _mm512_shuffle_epi32(v, _MM_PERM_BADC);
    using index = lane_index<T>;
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

using comparator = std::pair<unsigned char, unsigned char>;

// Networks with the fewest comparators for N inputs.
template<std::size_t N>
inline constexpr std::array<comparator, 0> network{};
template<>
inline constexpr auto network<2> = std::to_array<comparator>({{0, 1}});
template<>
inline constexpr auto network<3> = std::to_array<comparator>({{0, 2}, {0, 1}, {1, 2}});
template<>
inline constexpr auto network<4> = std::to_array<comparator>({{0, 2}, {1, 3}, {0, 1}, {2, 3}, {1, 2}});
template<>
inline constexpr auto network<5> = std::to_array<comparator>({
    {0, 3}, {1, 4}, {0, 2}, {1, 3}, {0, 1}, {2, 4}, {1, 2}, {3, 4}, {2, 3}});
template<>
inline constexpr auto network<6> = std::to_array<comparator>({
    {0, 5}, {1, 3}, {2, 4}, {1, 2}, {3, 4}, {0, 3}, {2, 5}, {0, 1}, {2, 3}, {4, 5}, {1, 2}, {3, 4}});
template<>
inline constexpr auto network<7> = std::to_array<comparator>({
    {0, 6}, {2, 3}, {4, 5}, {0, 2}, {1, 4}, {3, 6}, {0, 1}, {2, 5}, {3, 4}, {1, 2}, {4, 6},
    {2, 3}, {4, 5}, {1, 2}, {3, 4}, {5, 6}});
template<>
inline constexpr auto network<8> = std::to_array<comparator>({
    {0, 2}, {1, 3}, {4, 6}, {5, 7}, {0, 4}, {1, 5}, {2, 6}, {3, 7}, {0, 1}, {2, 3}, {4, 5}, {6, 7},
    {2, 4}, {3, 5}, {1, 4}, {3, 6}, {1, 2}, {3, 4}, {5, 6}});

// Call f with the constants 0 to N - 1. A plain loop over many rows is not always
// unrolled, and then every row takes a detour through memory.
template<std::size_t N, class F>
VIBES_SORT_INLINE void repeat(F f) {
    const auto all = [&]<std::size_t... I>(std::index_sequence<I...>) {
        VIBES_SORT_HERE (f(std::integral_constant<std::size_t, I>{}), ...);
    };
    VIBES_SORT_HERE all(std::make_index_sequence<N>{});
}

// Run a network on single keys or on whole rows of keys.
template<class O, class Key, std::size_t N>
VIBES_SORT_INLINE void run_network(Key (&key)[N]) {
    repeat<network<N>.size()>([&](auto i) { O::exchange(key[network<N>[i].first], key[network<N>[i].second]); });
}

// The bitonic merge steps that compare keys in different rows. Reversing one row
// of each pair lines its keys up with their partners, so nothing is transposed.
template<class O, std::size_t C, std::size_t Rows, std::size_t Group = Rows>
VIBES_SORT_INLINE void merge_rows(__m512i (&row)[Rows]) {
    if constexpr (Group > 1) {
        repeat<Rows / 2>([&](auto i) {
            constexpr std::size_t r = i % (Group / 2), first = i / (Group / 2) * Group;
            auto& high = row[first + Group - 1 - r];
            high = swap_lanes<typename O::key, C - 1>(high);
            O::exchange(row[first + r], high);
        });
        merge_rows<O, C, Rows, Group / 2>(row);
    }
}

// The remaining steps compare keys within a row, at half the distance each time.
template<class O, std::size_t D>
VIBES_SORT_INLINE __m512i merge_lanes(__m512i v) {
    if constexpr (D == 0) return v;
    else return merge_lanes<O, D / 2>(exchange_lanes<O, D, D>(v));
}

// Blocks of C / 2 columns are sorted in row-major order. Merge neighbours.
template<class O, std::size_t C, std::size_t Rows>
VIBES_SORT_INLINE void merge_columns(__m512i (&row)[Rows]) {
    if constexpr (C > 1) {
        merge_columns<O, C / 2>(row);
        merge_rows<O, C>(row);
        repeat<Rows>([&](auto r) { row[r] = merge_lanes<O, C / 4>(exchange_lanes<O, C - 1, C / 2>(row[r])); });
    }
}

// ---- Short inputs ----

// Up to 8 keys are loaded and stored one by one. Callers have often just written
// them one by one, and a vector load would have to wait for those stores.
inline constexpr std::size_t few = 8;

template<class T>
__m128i load_one(const T* from) {
    if constexpr (sizeof(T) == 2) return _mm_loadu_si16(from);
    else if constexpr (sizeof(T) == 4) return _mm_loadu_si32(from);
    else return _mm_loadu_si64(from);
}

template<class T>
void store_one(T* to, __m128i v) {
#if defined(__GNUC__)
    asm("" : "+v"(v));  // or neighbouring stores become a vector again
#endif
    if constexpr (sizeof(T) == 2) _mm_storeu_si16(to, v);
    else if constexpr (sizeof(T) == 4) _mm_storeu_si32(to, v);
    else _mm_storeu_si64(to, v);
}

// v, or 'other' if not 'yes'. Compilers must not see a branch in it.
inline __m128i choose(bool yes, __m128i v, __m128i other) {
    unsigned mask = yes;
#if defined(__GNUC__)
    asm("" : "+r"(mask));
#endif
    return _mm_mask_mov_epi64(other, static_cast<__mmask8>(mask), v);
}

// Exactly N keys.
template<class O, std::size_t N>
VIBES_SORT_FLAT void sort_exactly(typename O::key* keys) {
    __m128i key[N];
    repeat<N>([&](auto i) { key[i] = load_one(keys + i); });
    run_network<O>(key);
    repeat<N>([&](auto i) { store_one(keys + i, key[i]); });
}

// Sort 2 to 4 keys with N = 4, or 5 to 8 with N = 8. Missing keys become the last
// value in sort order. The number of keys causes no branch, because short inputs
// tend to differ in length and a wrong guess costs more than the whole sort.
template<class O, std::size_t N>
VIBES_SORT_FLAT void sort_few(typename O::key* keys, std::size_t n) {
    constexpr std::size_t sure = N == 4 ? 2 : 5;
    const auto padding = _mm512_castsi512_si128(splat(O::last_value()));
    const auto place = [&](std::size_t i) { return std::min(i, n - 1); };
    __m128i key[N];
    repeat<N>([&](auto i) {
        if constexpr (i < sure) key[i] = load_one(keys + i);
        else key[i] = choose(i < n, load_one(keys + place(i)), padding);
    });
    run_network<O>(key);
    // Padding lands on the last key first, and the right one then replaces it.
    repeat<N>([&](auto i) {
        constexpr std::size_t at = N - 1 - i;
        store_one(keys + (at < sure ? at : place(at)), key[at]);
    });
}

template<class T>
__m512i lane_numbers(std::size_t from = 0) {
    alignas(64) static constexpr auto table = [] {
        std::array<lane_index<T>, width<T>> a{};
        for (std::size_t i = 0; i < a.size(); ++i) a[i] = static_cast<lane_index<T>>(i);
        return a;
    }();
    const auto base = _mm512_load_si512(table.data()), by = broadcast(static_cast<lane_index<T>>(from));
    if constexpr (sizeof(T) == 2) return _mm512_add_epi16(base, by);
    else if constexpr (sizeof(T) == 4) return _mm512_add_epi32(base, by);
    else return _mm512_add_epi64(base, by);
}

// More than C / 2 and up to C keys in one vector, where C is at least 16.
template<class O, std::size_t C>
VIBES_SORT_FLAT VIBES_SORT_APART void sort_vector(typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    constexpr bool wide = C * sizeof(T) == 64;
    const auto end = keys + n - C / 2;
    __m512i v;
    if constexpr (wide)
        v = _mm512_inserti64x4(_mm512_castsi256_si512(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(keys))),
                               _mm256_loadu_si256(reinterpret_cast<const __m256i*>(end)), 1);
    else
        v = _mm512_castsi256_si512(_mm256_set_m128i(_mm_loadu_si128(reinterpret_cast<const __m128i*>(end)),
                                                    _mm_loadu_si128(reinterpret_cast<const __m128i*>(keys))));
    // The halves overlap in memory. Drop the repeated keys and pad the end.
    const auto padding = splat(O::last_value());
    const auto lanes = lane_numbers<T>();
    const auto upper = active(C) & ~active(C / 2);
    v = pick_lanes<T>(padding, active(n), add_where<T>(lanes, upper, C - n), v);
    const auto next = pick_lanes<T>(padding, active(n - 1), lane_numbers<T>(1), v);
    if (!O::after(v, next)) return;
    if (!(O::after(next, v) & active(n - 1))) {
        // Descending. The lane for key i takes key n - 1 - i.
        std::reverse(keys, keys + n);
        return;
    }
    __m512i row[1] = {v};
    merge_columns<O, C>(row);
    const auto tail = pick_lanes<T>(padding, active(C / 2), lane_numbers<T>(n - C / 2), row[0]);
    if constexpr (wide) {
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(keys), _mm512_castsi512_si256(row[0]));
        _mm256_storeu_si256(reinterpret_cast<__m256i*>(end), _mm512_castsi512_si256(tail));
    } else {
        _mm_storeu_si128(reinterpret_cast<__m128i*>(keys), _mm512_castsi512_si128(row[0]));
        _mm_storeu_si128(reinterpret_cast<__m128i*>(end), _mm512_castsi512_si128(tail));
    }
}

// More than Rows / 2 and up to Rows vectors of keys, as a matrix with one vector
// per row. The last vector in memory overlaps the one before it.
template<class O, std::size_t Rows>
VIBES_SORT_FLAT VIBES_SORT_APART void sort_rows(typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    constexpr auto w = O::lanes;
    const auto padding = splat(O::last_value());
    const auto last = (n - 1) / w, rest = n - last * w;
    __m512i row[Rows];
    repeat<Rows>([&](auto r) {
        if (r < Rows / 2 || r < last) row[r] = _mm512_loadu_si512(keys + r * w);
        else if (r == last)
            row[r] = pick_lanes<T>(padding, active(rest), lane_numbers<T>(w - rest), _mm512_loadu_si512(keys + n - w));
        else row[r] = padding;
    });
    run_network<O>(row);
    merge_columns<O, w>(row);
    repeat<Rows>([&](auto r) {
        if (r < Rows / 2 || r < last) _mm512_storeu_si512(keys + r * w, row[r]);
        else if (r == last)
            _mm512_storeu_si512(keys + n - w, pick_lanes2<T>(row[r - 1], lane_numbers<T>(rest), row[r]));
    });
}

// ---- Input that is already in order ----

// True once the keys are sorted, which takes no more than a look at the first
// vector for most other inputs. Descending keys are reversed. Needs more keys
// than one vector holds.
template<class O>
bool finish_ordered(typename O::key* keys, std::size_t n) {
    constexpr auto w = O::lanes;
    const auto none = [&](auto wrong) {
        const auto at = [&](std::size_t i) { return wrong(_mm512_loadu_si512(keys + i), _mm512_loadu_si512(keys + i + 1)); };
        for (std::size_t i = 0; i + w < n; i += w) if (at(i)) return false;
        return !at(n - 1 - w);
    };
    const auto falls = [](__m512i a, __m512i b) { return O::after(a, b); };
    const auto rises = [](__m512i a, __m512i b) { return O::after(b, a); };
    if (none(falls)) return true;
    if (!none(rises)) return false;
    std::reverse(keys, keys + n);
    return true;
}

template<class T>
inline constexpr std::size_t base_size = 16 * std::min<std::size_t>(16, width<T>);

template<class O>
VIBES_SORT_APART void sort_base(typename O::key* keys, std::size_t n);

// More than 8 and up to 16 vectors of keys. Both halves fit into registers one
// at a time, and a last bitonic merge joins them.
template<class O>
VIBES_SORT_FLAT VIBES_SORT_APART void sort_halves(typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    constexpr auto w = O::lanes;
    sort_rows<O, 8>(keys, 8 * w);
    sort_base<O>(keys + 8 * w, n - 8 * w);
    const auto padding = splat(O::last_value());
    const auto last = (n - 1) / w, rest = n - last * w;
    __m512i low[8], high[8];
    repeat<8>([&](auto r) {
        low[r] = _mm512_loadu_si512(keys + r * w);
        auto v = padding;
        if (8 + r < last) v = _mm512_loadu_si512(keys + (8 + r) * w);
        else if (8 + r == last)
            v = pick_lanes<T>(padding, active(rest), lane_numbers<T>(w - rest), _mm512_loadu_si512(keys + n - w));
        high[7 - r] = swap_lanes<T, w - 1>(v);
    });
    repeat<8>([&](auto r) { O::exchange(low[r], high[r]); });
    const auto finish = [](__m512i (&row)[8]) {
        repeat<4>([&](auto r) { O::exchange(row[r], row[r + 4]); });
        repeat<4>([&](auto r) { O::exchange(row[r + (r & 2)], row[r + (r & 2) + 2]); });
        repeat<4>([&](auto r) { O::exchange(row[2 * r], row[2 * r + 1]); });
        repeat<8>([&](auto r) { row[r] = merge_lanes<O, w / 2>(row[r]); });
    };
    finish(low);
    repeat<8>([&](auto r) { _mm512_storeu_si512(keys + r * w, low[r]); });
    finish(high);
    repeat<8>([&](auto r) {
        if (8 + r < last) _mm512_storeu_si512(keys + (8 + r) * w, high[r]);
        else if (8 + r == last)
            _mm512_storeu_si512(keys + n - w, pick_lanes2<T>(r > 0 ? high[r - (r > 0)] : low[7], lane_numbers<T>(rest), high[r]));
    });
}

// Partitioning needs a buffer of this size.
template<class T>
inline constexpr std::size_t buffer_size = base_size<T> + width<T>;

template<class O>
void sort_base(typename O::key* keys, std::size_t n) {
    constexpr auto w = O::lanes;
    if (n <= few) {
        if (n > 4) sort_few<O, 8>(keys, n);
        else if (n > 1) sort_few<O, 4>(keys, n);
        return;
    }
    if constexpr (w > 16) if (n <= 16) return sort_vector<O, 16>(keys, n);
    if constexpr (w > 8) if (n <= w) return sort_vector<O, w>(keys, n);
    if (finish_ordered<O>(keys, n)) return;
    if (n <= 2 * w) return sort_rows<O, 2>(keys, n);
    if (n <= 4 * w) return sort_rows<O, 4>(keys, n);
    if (n <= 8 * w) return sort_rows<O, 8>(keys, n);
    if constexpr (w <= 16) sort_halves<O>(keys, n);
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
        if (front <= base_size<T>) sort_base<O>(keys, front);
        else quicksort<O>(keys, front, depth, buffer, random);
        keys += front;
        n -= front;
        if (n <= base_size<T>) return sort_base<O>(keys, n);
        pivot = choose_pivot<O>(keys, n, random);
    }
}

template<class O>
VIBES_SORT_APART void sort_long(typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    if (finish_ordered<O>(keys, n)) return;
    alignas(64) T buffer[buffer_size<T>];
    random_bits random;
    quicksort<O>(keys, n, 2 * static_cast<int>(std::bit_width(n) - 1) + 4, buffer, random);
}

// Compiled into the caller, so that sorting a fixed number of keys, as in
// sort(a, a + 3), comes down to the comparators.
template<class O>
VIBES_SORT_INLINE void vector_sort(typename O::key* keys, std::size_t n) {
#if defined(__GNUC__)
    if (__builtin_constant_p(n)) {
        if (n < 2) return;
        if (n == 2) return sort_exactly<O, 2>(keys);
        if (n == 3) return sort_exactly<O, 3>(keys);
        if (n == 4) return sort_exactly<O, 4>(keys);
        if (n == 5) return sort_exactly<O, 5>(keys);
        if (n == 6) return sort_exactly<O, 6>(keys);
        if (n == 7) return sort_exactly<O, 7>(keys);
        if (n == 8) return sort_exactly<O, 8>(keys);
    }
#endif
    if (n <= base_size<typename O::key>) sort_base<O>(keys, n);
    else sort_long<O>(keys, n);
}

#endif // VIBES_SORT_AVX512
} // namespace vibes::detail::sorting
