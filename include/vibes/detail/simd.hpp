#pragma once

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
    (defined(__POPCNT__) || defined(_MSC_VER))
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

template<class T>
struct less_than {
    T value;
    constexpr bool operator()(const auto& x) const { return x < value; }
};

namespace detail {

template<class I>
concept integer_range = std::contiguous_iterator<I> &&
    std::integral<std::iter_value_t<I>> && !std::same_as<std::iter_value_t<I>, bool> &&
    (sizeof(std::iter_value_t<I>) <= 8) &&
    (!std::is_volatile_v<std::remove_reference_t<std::iter_reference_t<I>>>);

template<class I, class J>
concept same_integers = integer_range<I> && integer_range<J> &&
    std::same_as<std::iter_value_t<I>, std::iter_value_t<J>>;

template<class I, class P>
concept bound_comparison = integer_range<I> &&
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

// Low 'n' bits, with 1 <= n <= 64.
inline bits active(std::size_t n) { return ~bits{0} >> (64 - n); }

template<class T>
__m512i broadcast(T x) {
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
    if constexpr (sizeof(T) == 1) return _mm512_cmpeq_epi8_mask(a, b);
    if constexpr (sizeof(T) == 2) return _mm512_cmpeq_epi16_mask(a, b);
    if constexpr (sizeof(T) == 4) return _mm512_cmpeq_epi32_mask(a, b);
    return _mm512_cmpeq_epi64_mask(a, b);
}

template<class T>
bits below(__m512i a, __m512i b) {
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

// The smaller, or with Max the larger, value in each lane.
template<bool Max, class T>
__m512i extreme(__m512i a, __m512i b) {
    if constexpr (std::is_signed_v<T>) {
        if constexpr (sizeof(T) == 1) return Max ? _mm512_max_epi8(a, b) : _mm512_min_epi8(a, b);
        else if constexpr (sizeof(T) == 2) return Max ? _mm512_max_epi16(a, b) : _mm512_min_epi16(a, b);
        else if constexpr (sizeof(T) == 4) return Max ? _mm512_max_epi32(a, b) : _mm512_min_epi32(a, b);
        else return Max ? _mm512_max_epi64(a, b) : _mm512_min_epi64(a, b);
    } else {
        if constexpr (sizeof(T) == 1) return Max ? _mm512_max_epu8(a, b) : _mm512_min_epu8(a, b);
        else if constexpr (sizeof(T) == 2) return Max ? _mm512_max_epu16(a, b) : _mm512_min_epu16(a, b);
        else if constexpr (sizeof(T) == 4) return Max ? _mm512_max_epu32(a, b) : _mm512_min_epu32(a, b);
        else return Max ? _mm512_max_epu64(a, b) : _mm512_min_epu64(a, b);
    }
}

// Copy the extreme lane into every lane. Staying in vector registers avoids a
// round trip through a general register before the comparisons that follow.
template<bool Max, class T>
__m512i spread_extreme(__m512i x) {
    x = extreme<Max, T>(x, _mm512_shuffle_i64x2(x, x, 0x4e));
    x = extreme<Max, T>(x, _mm512_shuffle_i64x2(x, x, 0xb1));
    x = extreme<Max, T>(x, _mm512_shuffle_epi32(x, _MM_PERM_BADC));
    if constexpr (sizeof(T) <= 4) x = extreme<Max, T>(x, _mm512_shuffle_epi32(x, _MM_PERM_CDAB));
    if constexpr (sizeof(T) <= 2) x = extreme<Max, T>(x, _mm512_rol_epi32(x, 16));
    if constexpr (sizeof(T) == 1)
        x = extreme<Max, T>(x, _mm512_or_si512(_mm512_slli_epi16(x, 8), _mm512_srli_epi16(x, 8)));
    return x;
}

// Extreme of each lane over at least one full vector. Four independent chains
// hide the latency of min and max. Repeating an element cannot change the
// result, so the tail is one full load that overlaps earlier elements.
template<bool Max, class T>
__m512i extreme_lanes(const T* p, std::size_t n) {
    constexpr auto w = width<T>;
    const auto load = [p](std::size_t i) { return _mm512_loadu_si512(p + i); };
    auto a = load(0);
    std::size_t i = w;
    if (n >= 4 * w) {
        auto b = load(w), c = load(2 * w), d = load(3 * w);
        for (i = 4 * w; n - i >= 4 * w; i += 4 * w) {
            a = extreme<Max, T>(a, load(i));
            b = extreme<Max, T>(b, load(i + w));
            c = extreme<Max, T>(c, load(i + 2 * w));
            d = extreme<Max, T>(d, load(i + 3 * w));
        }
        a = extreme<Max, T>(extreme<Max, T>(a, b), extreme<Max, T>(c, d));
    }
    for (; n - i >= w; i += w) a = extreme<Max, T>(a, load(i));
    return i == n ? a : extreme<Max, T>(a, load(n - w));
}

// Position of a value known to be present, given in every lane of 'value'.
template<class T>
std::size_t position(const T* p, std::size_t n, const __m512i& value) {
    return first_match<false>(p, n, [&](__m512i x, std::size_t) { return matches<T>(x, value); });
}

// Long enough that the check after each block costs little, and short enough
// that the position search stays within the L1 cache.
template<class T>
inline constexpr std::size_t extreme_block = 8192 / sizeof(T);

// A long range is read once. The four chains run on across blocks, and a check
// after each block notes where the extreme last improved. Only a strictly better
// value counts, so the earliest tie wins and the position search stays in that block.
template<bool Max, class T>
std::size_t extreme_index_long(const T* p, std::size_t n) {
    constexpr auto w = width<T>, block = extreme_block<T>;
    const auto better = [](const __m512i& x, const __m512i& y) {
        return Max ? below<T>(y, x) : below<T>(x, y);
    };
    std::size_t at = 0, length = w;
    auto a = _mm512_loadu_si512(p);
    auto best = spread_extreme<Max, T>(a);
    auto b = best, c = best, d = best;
    // The first vector covers the elements before the next cache line.
    const auto address = reinterpret_cast<std::uintptr_t>(p);
    std::size_t i = ((64 - address) & 63) / sizeof(T);
    for (; n - i >= block; i += block) {
        for (auto q = p + i, end = q + block; q != end; q += 4 * w) {
            a = extreme<Max, T>(a, _mm512_loadu_si512(q));
            b = extreme<Max, T>(b, _mm512_loadu_si512(q + w));
            c = extreme<Max, T>(c, _mm512_loadu_si512(q + 2 * w));
            d = extreme<Max, T>(d, _mm512_loadu_si512(q + 3 * w));
        }
        const auto lanes = extreme<Max, T>(extreme<Max, T>(a, b), extreme<Max, T>(c, d));
        if (better(lanes, best)) {
            best = spread_extreme<Max, T>(lanes);
            at = i;
            length = block;
        }
    }
    if (i != n) {
        // Read back over earlier elements if less than one vector is left.
        i = std::min(i, n - w);
        const auto lanes = extreme_lanes<Max>(p + i, n - i);
        if (better(lanes, best)) {
            best = spread_extreme<Max, T>(lanes);
            at = i;
            length = n - i;
        }
    }
    return at + position(p + at, length, best);
}

// Index of the first smallest, or with Max the first largest, element. Requires
// at least one full vector.
template<bool Max, class T>
std::size_t extreme_index(const T* p, std::size_t n) {
    if (n >= 2 * extreme_block<T>) return extreme_index_long<Max>(p, n);
    return position(p, n, spread_extreme<Max, T>(extreme_lanes<Max>(p, n)));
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

template<bool Invert, class T, class Test>
std::size_t pack(const T* p, std::size_t n, T* dest, Test compare) {
    std::size_t written = 0, i = 0;
    const auto emit = [&](__m512i v, bits live) {
        const bits hits = compare(v, i, live);
        const bits keep = live & (Invert ? ~hits : hits);
        // Load before writing. For in-place removal, written never passes the input.
        static_assert(can_compress<T>);
        if constexpr (sizeof(T) == 4) _mm512_mask_compressstoreu_epi32(dest + written, keep, v);
        else if constexpr (sizeof(T) == 8) _mm512_mask_compressstoreu_epi64(dest + written, keep, v);
#ifdef __AVX512VBMI2__
        else if constexpr (sizeof(T) == 1) _mm512_mask_compressstoreu_epi8(dest + written, keep, v);
        else _mm512_mask_compressstoreu_epi16(dest + written, keep, v);
#endif
        written += std::popcount(keep);
    };
    for (; n - i >= width<T>; i += width<T>) emit(_mm512_loadu_si512(p + i), active(width<T>));
    if (i != n) {
        const auto live = active(n - i);
        emit(load_tail(p + i, live), live);
    }
    return written;
}

template<bool Invert, class T, class P>
std::size_t compact(const T* p, std::size_t n, T* dest, P pred) {
    return pack<Invert>(p, n, dest, [compare = compare_to<T>(pred)](__m512i x, std::size_t, bits) {
        return compare(x);
    });
}

template<class T>
std::size_t unique_values(const T* p, std::size_t n, T* dest) {
    // The first value always survives. Each subsequent lane compares with its
    // original predecessor, including the first lane across a block boundary.
    dest[0] = p[0];
    return 1 + pack<true>(p + 1, n - 1, dest + 1, [p](__m512i x, std::size_t i, bits live) {
        return matches<T>(x, load_tail(p + i, live));
    });
}

#endif // VIBES_AVX512
} // namespace detail
} // namespace vibes
