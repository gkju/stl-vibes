#pragma once

#include "sort_simd.hpp"

#include <algorithm>
#include <bit>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <type_traits>

// The user-facing algorithms are header-only. Build all translation units with
// the same ISA options. A baseline build does not need x86 intrinsics.
#if !defined(VIBES_DISABLE_SIMD) && defined(__AVX512F__) && defined(__AVX512BW__) && \
    defined(__AVX512VL__) && (defined(__POPCNT__) || defined(_MSC_VER))
#include <immintrin.h>
#define VIBES_AVX512 1
#else
#define VIBES_AVX512 0
#endif

namespace vibes {

// Bound comparisons opt in to a known scalar operation without inspecting a lambda.
template<class T>
struct equal_to {
    T value;
    constexpr bool operator()(const auto& x) const { return x == value; }
};
template<class T> equal_to(T) -> equal_to<T>; // Clang 16 needs these.

template<class T>
struct less_than {
    T value;
    constexpr bool operator()(const auto& x) const { return x < value; }
};
template<class T> less_than(T) -> less_than<T>;

namespace detail {

template<class I>
concept integer_range = std::contiguous_iterator<I> &&
    std::integral<std::iter_value_t<I>> && !std::same_as<std::iter_value_t<I>, bool> &&
    (sizeof(std::iter_value_t<I>) <= 8) &&
    (!std::is_volatile_v<std::remove_reference_t<std::iter_reference_t<I>>>);

template<class I, class J>
concept same_integers = integer_range<I> && integer_range<J> &&
    std::same_as<std::iter_value_t<I>, std::iter_value_t<J>>;

template<class I>
concept real_range = std::contiguous_iterator<I> &&
    (std::same_as<std::iter_value_t<I>, float> || std::same_as<std::iter_value_t<I>, double>) &&
    !std::is_volatile_v<std::remove_reference_t<std::iter_reference_t<I>>>;

template<class I>
concept lane_range = integer_range<I> || real_range<I>;

template<class I, class J>
concept same_lanes = lane_range<I> && lane_range<J> && std::same_as<std::iter_value_t<I>, std::iter_value_t<J>>;

template<class I, class P>
concept bound_comparison = lane_range<I> &&
    (std::same_as<P, equal_to<std::iter_value_t<I>>> ||
     std::same_as<P, less_than<std::iter_value_t<I>>>);

#if VIBES_AVX512

using bits = std::uint64_t;
template<class T>
inline constexpr std::size_t width = 64 / sizeof(T);

template<class I>
constexpr bool use_blocks(I first, I last) {
    return !std::is_constant_evaluated() &&
           last - first >= static_cast<std::iter_difference_t<I>>(width<std::iter_value_t<I>>);
}

// Kernels that can finish on a masked vector pay off before a vector is full.
template<class I>
constexpr bool use_lanes(I first, I last, std::iter_difference_t<I> least = 8) {
    return !std::is_constant_evaluated() && last - first >= least;
}

// Loops that write one output per element and have no branch on the data take the host
// about a cycle per element. A caller who reads the output at once also waits for a masked
// store. From here on vector code pays for both.
inline constexpr std::ptrdiff_t output_start = 16;

// Compilers fill short ranges as fast, but by default with half as wide vectors.
template<class T>
inline constexpr std::ptrdiff_t fill_start = 256 / sizeof(T);

// Whether counting gains from more than what compilers make of a plain loop.
template<class T>
inline constexpr bool counts_lanes = true;

// From how many elements on each call uses vector code. A wide load of elements that were
// stored one by one just before waits until all the stores are done, about 5 ns. The host's loop
// reads each from its own store. So vector code starts where that loop takes about as long, or
// earlier where the host mispredicts more than that. narrow_algorithms.hpp has other numbers.
// These were read from a Zen 5 and a cloud Xeon (Ice Lake), not from laptops. Any number gives
// right answers. bench/sequence/written.cpp measures them again, see the README there.
inline constexpr std::ptrdiff_t search_start = 16; // find, find_if, find_if_not
inline constexpr std::ptrdiff_t mismatch_start = 20;
inline constexpr std::ptrdiff_t compare_start = 16; // equal, lexicographical_compare
template<class T>
inline constexpr std::ptrdiff_t adjacent_start = 20;
template<class T>
inline constexpr std::ptrdiff_t sorted_start = 20;
template<class T>
inline constexpr std::ptrdiff_t count_start = 8;
template<class T>
inline constexpr std::ptrdiff_t extremes_start = 24;
template<class T>
inline constexpr std::ptrdiff_t both_extremes_start = 8;
inline constexpr std::ptrdiff_t bounds_start = 4; // equal_range
template<class T>
constexpr bool use_bound(std::ptrdiff_t) { return true; } // For the other binary searches.
// The filters, by whether they work in place or copy, and what they ask of the elements:
// a known comparison, any predicate, or whether they equal the one ahead.
enum class filter { known, known_copy, any, any_copy, unique, unique_copy };
template<class T, filter F>
inline constexpr std::ptrdiff_t filter_start =
    F == filter::known ? 16 : F == filter::unique ? (sizeof(T) == 8 ? 32 : 24) : F == filter::unique_copy ? 32 : 8;

// Low 'n' bits, with 1 <= n <= 64.
inline bits active(std::size_t n) { return ~bits{0} >> (64 - n); }
inline bits low_lanes(std::size_t n) { return n < 64 ? (bits{1} << n) - 1 : ~bits{0}; }

template<class T>
__m512i broadcast(T x) {
    if constexpr (std::same_as<T, float>) return _mm512_castps_si512(_mm512_set1_ps(x));
    if constexpr (std::same_as<T, double>) return _mm512_castpd_si512(_mm512_set1_pd(x));
    if constexpr (sizeof(T) == 1) return _mm512_set1_epi8(static_cast<char>(x));
    if constexpr (sizeof(T) == 2) return _mm512_set1_epi16(static_cast<short>(x));
    if constexpr (sizeof(T) == 4) return _mm512_set1_epi32(static_cast<int>(x));
    return _mm512_set1_epi64(static_cast<long long>(x));
}

template<class T>
__m512i load_tail(const T* p, bits mask) {
    if constexpr (sizeof(T) == 1) return _mm512_maskz_loadu_epi8(mask, p);
    if constexpr (sizeof(T) == 2) return _mm512_maskz_loadu_epi16(mask, p);
    if constexpr (sizeof(T) == 4) return _mm512_maskz_loadu_epi32(mask, p);
    return _mm512_maskz_loadu_epi64(mask, p);
}

template<class T>
bits matches(__m512i a, __m512i b) {
    if constexpr (std::same_as<T, float>)
        return _mm512_cmp_ps_mask(_mm512_castsi512_ps(a), _mm512_castsi512_ps(b), _CMP_EQ_OQ);
    if constexpr (std::same_as<T, double>)
        return _mm512_cmp_pd_mask(_mm512_castsi512_pd(a), _mm512_castsi512_pd(b), _CMP_EQ_OQ);
    if constexpr (sizeof(T) == 1) return _mm512_cmpeq_epi8_mask(a, b);
    if constexpr (sizeof(T) == 2) return _mm512_cmpeq_epi16_mask(a, b);
    if constexpr (sizeof(T) == 4) return _mm512_cmpeq_epi32_mask(a, b);
    return _mm512_cmpeq_epi64_mask(a, b);
}

template<class T>
bits below(__m512i a, __m512i b) {
    if constexpr (std::same_as<T, float>)
        return _mm512_cmp_ps_mask(_mm512_castsi512_ps(a), _mm512_castsi512_ps(b), _CMP_LT_OQ);
    if constexpr (std::same_as<T, double>)
        return _mm512_cmp_pd_mask(_mm512_castsi512_pd(a), _mm512_castsi512_pd(b), _CMP_LT_OQ);
    if constexpr (std::is_signed_v<T>) {
        if constexpr (sizeof(T) == 1) return _mm512_cmplt_epi8_mask(a, b);
        if constexpr (sizeof(T) == 2) return _mm512_cmplt_epi16_mask(a, b);
        if constexpr (sizeof(T) == 4) return _mm512_cmplt_epi32_mask(a, b);
        return _mm512_cmplt_epi64_mask(a, b);
    } else {
        if constexpr (sizeof(T) == 1) return _mm512_cmplt_epu8_mask(a, b);
        if constexpr (sizeof(T) == 2) return _mm512_cmplt_epu16_mask(a, b);
        if constexpr (sizeof(T) == 4) return _mm512_cmplt_epu32_mask(a, b);
        return _mm512_cmplt_epu64_mask(a, b);
    }
}

// Up to one vector. Lanes beyond n repeat 'fill'.
template<class T>
__m512i load_up_to(const T* p, std::size_t n, __m512i fill) {
    if (n >= width<T>) return _mm512_loadu_si512(p);
    const auto mask = active(n);
    if constexpr (sizeof(T) == 1) return _mm512_mask_loadu_epi8(fill, mask, p);
    else if constexpr (sizeof(T) == 2) return _mm512_mask_loadu_epi16(fill, static_cast<__mmask32>(mask), p);
    else if constexpr (sizeof(T) == 4) return _mm512_mask_loadu_epi32(fill, static_cast<__mmask16>(mask), p);
    else return _mm512_mask_loadu_epi64(fill, static_cast<__mmask8>(mask), p);
}

template<class T, class P>
auto compare_to(P pred) {
    // Keep the closure scalar. Passing a captured __m512i by value can produce
    // a misaligned 64-byte stack store with MinGW GCC 13. The broadcast is invariant.
    return [pred](__m512i x) {
        const auto value = broadcast(pred.value);
        if constexpr (std::same_as<P, less_than<T>>) return below<T>(x, value);
        else return matches<T>(x, value);
    };
}

// Scan full blocks in order. A masked load protects the page boundary and the
// live mask excludes zero-filled lanes from both positive and negative tests.
template<bool Invert, class T, class Test>
std::size_t first_match(const T* p, std::size_t n, Test test) {
    constexpr auto w = width<T>;
    const auto select = [](bits mask, bits live) {
        return live & (Invert ? ~mask : mask);
    };
    std::size_t i = 0;
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC unroll 4
#endif
    for (; n - i >= w; i += w) {
        auto mask = select(test(_mm512_loadu_si512(p + i), i), active(w));
        if (mask) return i + std::countr_zero(mask);
    }
    if (i != n) {
        const auto live = active(n - i);
        auto mask = select(test(load_tail(p + i, live), i), live);
        if (mask) return i + std::countr_zero(mask);
    }
    return n;
}

template<bool Invert, class T, class P>
std::size_t scan(const T* p, std::size_t n, P pred) {
    const auto compare = compare_to<T>(pred);
    if constexpr (sizeof(T) == 1 && !Invert && std::same_as<P, equal_to<T>>) {
        // Keep the first cache line inline. libc's multi-block byte search
        // outperformed the single-mask loop on long misses.
        if (n >= width<T>) {
            const auto hits = compare(_mm512_loadu_si512(p));
            if (hits) return std::countr_zero(hits);
            if (n == width<T>) return n;
            const auto hit = std::memchr(p + width<T>, pred.value, n - width<T>);
            return hit ? static_cast<const T*>(hit) - p : n;
        }
    }
    return first_match<Invert>(p, n, [=](__m512i x, std::size_t) { return compare(x); });
}

template<bool Invert, class T>
std::size_t compare_ranges(const T* a, const T* b, std::size_t n) {
    return first_match<Invert>(a, n, [=](__m512i x, std::size_t i) {
        const auto y = n - i >= width<T> ? _mm512_loadu_si512(b + i)
                                          : load_tail(b + i, active(n - i));
        return matches<T>(x, y);
    });
}

template<class T, class P>
std::size_t count_matches(const T* p, std::size_t n, P pred) {
#ifdef __clang__
    if constexpr (sizeof(T) == 8) { // Clang's own loop is faster
        std::size_t matched = 0;
        for (std::size_t i = 0; i != n; ++i) matched += pred(p[i]);
        return matched;
    }
#endif
    const auto compare = compare_to<T>(pred);
    std::size_t total = 0, i = 0;
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC unroll 4
#endif
    for (; n - i >= width<T>; i += width<T>)
        total += std::popcount(compare(_mm512_loadu_si512(p + i)));
    if (i != n) {
        const auto live = active(n - i);
        total += std::popcount(live & compare(load_tail(p + i, live)));
    }
    return total;
}

template<class T>
void masked_store(T* dest, bits mask, __m512i v) {
    if constexpr (sizeof(T) == 1) _mm512_mask_storeu_epi8(dest, mask, v);
    else if constexpr (sizeof(T) == 2) _mm512_mask_storeu_epi16(dest, mask, v);
    else if constexpr (sizeof(T) == 4) _mm512_mask_storeu_epi32(dest, mask, v);
    else _mm512_mask_storeu_epi64(dest, mask, v);
}

template<class T, class P>
void replace_matches(T* p, std::size_t n, P pred, T replacement) {
    const auto compare = compare_to<T>(pred);
    const auto value = broadcast(replacement);
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>)
        masked_store(p + i, compare(_mm512_loadu_si512(p + i)), value);
    if (i != n) {
        const auto live = active(n - i);
        masked_store(p + i, live & compare(load_tail(p + i, live)), value);
    }
}

// Byte and word compression require VBMI2 in addition to AVX-512BW.
template<class T>
inline constexpr bool can_compress =
#ifdef __AVX512VBMI2__
    true;
#else
    sizeof(T) >= 4;
#endif

// Pack the kept lanes in a register, then store them. The form that packs straight
// into memory is microcoded on Zen 4 and Zen 5. The mask must keep something.
template<class T>
void compress(T* dest, bits keep, __m512i v) {
    static_assert(can_compress<T>);
    const auto count = active(static_cast<std::size_t>(std::popcount(keep)));
    if constexpr (sizeof(T) == 4) v = _mm512_maskz_compress_epi32(static_cast<__mmask16>(keep), v);
    else if constexpr (sizeof(T) == 8) v = _mm512_maskz_compress_epi64(static_cast<__mmask8>(keep), v);
#ifdef __AVX512VBMI2__
    else if constexpr (sizeof(T) == 1) v = _mm512_maskz_compress_epi8(keep, v);
    else v = _mm512_maskz_compress_epi16(static_cast<__mmask32>(keep), v);
#endif
    masked_store(dest, count, v);
}

// Bytes need VBMI to move to any place, which no CPU with VBMI2 lacks.
template<class T>
inline constexpr bool can_move =
#ifdef __AVX512VBMI__
    true;
#else
    sizeof(T) > 1;
#endif

template<class T>
inline constexpr auto lane_numbers = [] {
    using number = std::conditional_t<sizeof(T) == 1, std::uint8_t, std::conditional_t<sizeof(T) == 2, std::uint16_t,
                   std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>>;
    struct { alignas(64) number at[3 * width<T>]; } all{};
    for (std::size_t i = 0; i < 3 * width<T>; ++i) all.at[i] = static_cast<number>(i);
    return all;
}();

// Lane j of the result is lane at[j] of x, counted modulo the width.
template<class T>
__m512i moved(const void* at, __m512i x) {
    static_assert(can_move<T>);
    const auto lanes = _mm512_loadu_si512(at);
    if constexpr (sizeof(T) == 8) return _mm512_permutexvar_epi64(lanes, x);
    else if constexpr (sizeof(T) == 4) return _mm512_permutexvar_epi32(lanes, x);
    else if constexpr (sizeof(T) == 2) return _mm512_permutexvar_epi16(lanes, x);
#ifdef __AVX512VBMI__
    else return _mm512_permutexvar_epi8(lanes, x);
#endif
}

// Write back the first n lanes over the elements they came from, at least 8 and less than a
// vector. Whoever reads next to a masked store waits for it, so two plain ones do it where they can.
// The front goes last: a loop that reads vectors from the front then finds each in one store.
template<class T>
VIBES_SORT_INLINE void put_back(T* p, std::size_t n, __m512i x) {
    if constexpr (can_move<T>) {
        const auto ends = [&](auto part) {
            constexpr auto lanes = sizeof(part) / sizeof(T);
            const auto end = moved<T>(lane_numbers<T>.at + (n - lanes), x);
            std::memcpy(&part, &end, sizeof(part));
            std::memcpy(static_cast<void*>(p + (n - lanes)), &part, sizeof(part));
            std::memcpy(&part, &x, sizeof(part));
            std::memcpy(static_cast<void*>(p), &part, sizeof(part));
        };
        if (sizeof(T) >= 4 || n * sizeof(T) >= 32) ends(__m256i{});
        else if (sizeof(T) == 2 || n >= 16) ends(__m128i{});
        else ends(std::uint64_t{});
    } else masked_store(p, active(n), x);
}

// The kept lanes first, and after them any others.
template<class T>
__m512i kept_first(bits keep, __m512i x) {
    if constexpr (sizeof(T) == 4) return _mm512_mask_compress_epi32(x, static_cast<__mmask16>(keep), x);
    else if constexpr (sizeof(T) == 8) return _mm512_mask_compress_epi64(x, static_cast<__mmask8>(keep), x);
#ifdef __AVX512VBMI2__
    else if constexpr (sizeof(T) == 1) return _mm512_mask_compress_epi8(x, keep, x);
    else return _mm512_mask_compress_epi16(x, static_cast<__mmask32>(keep), x);
#endif
}

// The end of a filter that works in place: a full block x and a shorter one y, n elements in all.
// A masked store would make whoever reads the result wait. The range has room for two plain ones,
// and the lanes after the kept ones may hold anything. The front goes last, so that a loop from
// there finds its first vector in one store, and the end only counts from the second on.
template<class T>
std::size_t pack_end(T* p, std::size_t n, bits keep_x, __m512i x, bits keep_y, __m512i y) {
    const auto count = static_cast<std::size_t>(std::popcount(keep_x));
    x = kept_first<T>(keep_x, x);
    y = kept_first<T>(keep_y, y);
    // Element n - w + j is lane n - w + j - count of y, and the permutations count modulo w.
    const auto end = moved<T>(lane_numbers<T>.at + (n - count), y);
    const bits rest = ~low_lanes(count);
    if constexpr (sizeof(T) == 8) x = _mm512_mask_expand_epi64(x, static_cast<__mmask8>(rest), y);
    else if constexpr (sizeof(T) == 4) x = _mm512_mask_expand_epi32(x, static_cast<__mmask16>(rest), y);
#ifdef __AVX512VBMI2__
    else if constexpr (sizeof(T) == 2) x = _mm512_mask_expand_epi16(x, static_cast<__mmask32>(rest), y);
    else x = _mm512_mask_expand_epi8(x, rest, y);
#endif
    _mm512_storeu_si512(p + n - width<T>, end);
    _mm512_storeu_si512(p, x);
    return count + static_cast<std::size_t>(std::popcount(keep_y));
}

// Filter p[0, n) in place. Ask kept(i, x, before, live) for each block x: which lanes stay.
// It gets the block before too, from a register, as the output may lie over it by now.
// What a full block writes never passes the end of that block, which is already loaded.
// While all elements stay, nothing is written, so whoever reads them next doesn't wait for a store.
template<class T, class Kept>
std::size_t pack_here(T* p, std::size_t n, Kept kept) {
    constexpr auto w = width<T>;
    if (n < w) {
        const auto live = active(n);
        const auto x = load_tail(p, live);
        const bits keep = kept(std::size_t{0}, x, _mm512_setzero_si512(), live);
        if (keep == live) return n;
        put_back(p, n, kept_first<T>(keep, x));
        return static_cast<std::size_t>(std::popcount(keep));
    }
    auto before = _mm512_setzero_si512();
    std::size_t i = 0;
    constexpr auto least = can_move<T> ? 2 * w : w;
    for (; n - i >= least; i += w) {
        const auto x = _mm512_loadu_si512(p + i);
        if (kept(i, x, before, active(w)) != active(w)) break;
        before = x;
    }
    auto written = i;
    for (; n - i >= least; i += w) {
        const auto x = _mm512_loadu_si512(p + i);
        const bits keep = kept(i, x, before, active(w));
        before = x;
        _mm512_storeu_si512(p + written, kept_first<T>(keep, x));
        written += static_cast<std::size_t>(std::popcount(keep));
    }
    if (i == n) return written;
    if constexpr (can_move<T>) {
        const auto x = _mm512_loadu_si512(p + i);
        const bits keep_x = kept(i, x, before, active(w));
        if (n - i == w) {
            if (written == i && keep_x == active(w)) return n;
            _mm512_storeu_si512(p + written, kept_first<T>(keep_x, x));
            return written + static_cast<std::size_t>(std::popcount(keep_x));
        }
        const auto live = active(n - i - w);
        const auto y = load_tail(p + i + w, live);
        const bits keep_y = kept(i + w, y, x, live);
        if (written == i && keep_x == active(w) && keep_y == live) return n;
        return written + pack_end(p + written, n - i, keep_x, x, keep_y, y);
    } else {
        const auto live = active(n - i);
        const auto x = load_tail(p + i, live);
        const bits keep = kept(i, x, before, live);
        if (keep) compress(p + written, keep, x);
        return written + static_cast<std::size_t>(std::popcount(keep));
    }
}

template<bool Invert, class T, class Test>
std::size_t pack(const T* p, std::size_t n, T* dest, Test compare) {
    if (!dest) return 0; // A valid null output implies zero matches.
    std::size_t written = 0, i = 0;
    const auto kept = [&](__m512i v, bits live) {
        const bits hits = compare(v, i, live);
        return live & (Invert ? ~hits : hits);
    };
    for (; n - i >= width<T>; i += width<T>) {
        const auto v = _mm512_loadu_si512(p + i);
        const bits keep = kept(v, active(width<T>));
        if (!keep) continue;
        compress(dest + written, keep, v);
        written += std::popcount(keep);
    }
    if (i != n) {
        const auto live = active(n - i);
        const auto v = load_tail(p + i, live);
        const bits keep = kept(v, live);
        if (keep) compress(dest + written, keep, v);
        written += std::popcount(keep);
    }
    return written;
}

// Use one comparison for both stable output streams. A stream may be
// empty, so never form an offset from a null output pointer.
template<class T, class P>
std::size_t split_copy(const T* p, std::size_t n, T* yes, T* no, P pred) {
    const auto compare = compare_to<T>(pred);
    std::size_t i = 0, accepted = 0;
    const auto emit = [&](__m512i x, bits live) {
        const bits keep = compare(x) & live;
        if (keep) compress(yes + accepted, keep, x);
        if (live != keep) compress(no + (i - accepted), live ^ keep, x);
        accepted += std::popcount(keep);
    };
    for (; n - i >= width<T>; i += width<T>) emit(_mm512_loadu_si512(p + i), active(width<T>));
    if (i != n) {
        const auto m = active(n - i);
        emit(load_tail(p + i, m), m);
    }
    return accepted;
}

template<class T, class P>
void replace_to(const T* p, std::size_t n, T* out, P pred, T replacement) {
    if constexpr (sizeof(T) >= 4) { // compilers do as well here, and better on short ranges
        for (std::size_t i = 0; i != n; ++i) out[i] = pred(p[i]) ? replacement : p[i];
        return;
    }
    const auto compare = compare_to<T>(pred);
    const auto value = broadcast(replacement);
    const auto blend = [&](__m512i x) {
        const bits m = compare(x);
        if constexpr (sizeof(T) == 1) return _mm512_mask_mov_epi8(x, m, value);
        if constexpr (sizeof(T) == 2) return _mm512_mask_mov_epi16(x, m, value);
        if constexpr (sizeof(T) == 4) return _mm512_mask_mov_epi32(x, m, value);
        return _mm512_mask_mov_epi64(x, m, value);
    };
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>)
        _mm512_storeu_si512(out + i, blend(_mm512_loadu_si512(p + i)));
    if (i != n) {
        const auto m = active(n - i);
        masked_store(out + i, m, blend(load_tail(p + i, m)));
    }
}

// InPlace: dest is p.
template<bool Invert, bool InPlace = false, class T, class P>
std::size_t compact(const T* p, std::size_t n, T* dest, P pred) {
    const auto compare = compare_to<T>(pred);
    if constexpr (InPlace)
        return pack_here(dest, n, [&](std::size_t, __m512i x, __m512i, bits live) {
            return live & (Invert ? ~compare(x) : compare(x));
        });
    else return pack<Invert>(p, n, dest, [&](__m512i x, std::size_t, bits) { return compare(x); });
}

// Shift by D elements across the entire ZMM, including the 128-bit lane
// boundaries. The freed lanes take the last elements of 'prev'.
template<int D, class T>
__m512i shift_in(__m512i x, __m512i prev) {
    constexpr int bytes = D * static_cast<int>(sizeof(T));
    if constexpr (bytes % 8 == 0 && sizeof(T) == 8) return _mm512_alignr_epi64(x, prev, 8 - D);
    else if constexpr (bytes % 4 == 0) return _mm512_alignr_epi32(x, prev, 16 - bytes / 4);
    else return _mm512_alignr_epi8(x, _mm512_alignr_epi32(x, prev, 12), 16 - bytes);
}

template<bool InPlace = false, class T>
std::size_t unique_values(const T* p, std::size_t n, T* dest) {
    // The first value always survives. Every other lane compares with its original
    // predecessor. The last block stays in a register, because reading its end from
    // memory again would wait for the output just written over it.
    const auto kept = [](std::size_t i, __m512i x, __m512i before, bits live) {
        return live & (~matches<T>(x, shift_in<1, T>(x, before)) | bits{i == 0});
    };
    if constexpr (InPlace) return pack_here(dest, n, kept);
    auto before = _mm512_setzero_si512();
    std::size_t written = 0, i = 0;
    for (; n - i >= width<T>; i += width<T>) {
        const auto x = _mm512_loadu_si512(p + i);
        const bits keep = kept(i, x, before, active(width<T>));
        before = x;
        if (keep) compress(dest + written, keep, x);
        written += std::popcount(keep);
    }
    if (i != n) {
        const auto live = active(n - i);
        const auto x = load_tail(p + i, live);
        const bits keep = kept(i, x, before, live);
        if (keep) compress(dest + written, keep, x);
        written += std::popcount(keep);
    }
    return written;
}

#endif // VIBES_AVX512
} // namespace detail
} // namespace vibes

// Whether find, copy_if and the like have vector versions here.
#include "narrow_algorithms.hpp"
#if VIBES_AVX512 || VIBES_NARROW == 32
#define VIBES_LANES 1
#else
#define VIBES_LANES 0
#endif
