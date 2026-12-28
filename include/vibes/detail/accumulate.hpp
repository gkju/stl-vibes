#pragma once

#include "simd.hpp"

#if VIBES_AVX512
namespace vibes::detail {

// Each 32-bit lane contains either one input or the sum of two 16-bit
// inputs. Extend before adding when the caller uses a 64-bit accumulator.
template<bool Signed>
inline __m512i sum_pairs_32(__m512i x) {
    if constexpr (Signed) {
        const auto lo = _mm512_srai_epi64(_mm512_slli_epi64(x, 32), 32);
        return _mm512_add_epi64(lo, _mm512_srai_epi64(x, 32));
    } else {
        const auto lo = _mm512_and_si512(x, _mm512_set1_epi64(0xffffffffLL));
        return _mm512_add_epi64(lo, _mm512_srli_epi64(x, 32));
    }
}

template<class V, class T>
inline __m512i sum_terms(__m512i x) {
    if constexpr (sizeof(V) == 1) {
        // SAD against zero sums eight bytes per 64-bit lane. Bias signed
        // bytes into [0,255] and undo the bias, including zeroed tail lanes.
        if constexpr (std::is_signed_v<V>) {
            const auto biased = _mm512_xor_si512(x, _mm512_set1_epi8(-128));
            const auto sums = _mm512_sad_epu8(biased, _mm512_setzero_si512());
            return _mm512_sub_epi64(sums, _mm512_set1_epi64(8 * 128));
        }
        return _mm512_sad_epu8(x, _mm512_setzero_si512());
    } else {
        if constexpr (sizeof(V) == 2) {
            if constexpr (std::is_signed_v<V>)
                x = _mm512_madd_epi16(x, _mm512_set1_epi16(1));
            else
                x = _mm512_add_epi32(_mm512_and_si512(x, _mm512_set1_epi32(0xffff)),
                                     _mm512_srli_epi32(x, 16));
        }
        if constexpr (sizeof(V) < 8 && sizeof(T) == 8)
            return sum_pairs_32<std::is_signed_v<V>>(x);
        return x;
    }
}

// Keep all intermediate additions in wrapping SIMD lanes. A partial sum can
// exceed the signed range even when every prefix of the original sum fits.
template<bool Wide>
inline auto horizontal_sum(__m512i x) {
    const auto lo = _mm512_castsi512_si256(x);
    const auto hi = _mm512_extracti64x4_epi64(x, 1);
    if constexpr (Wide) {
        const auto halves = _mm256_add_epi64(lo, hi);
        auto pair = _mm_add_epi64(_mm256_castsi256_si128(halves), _mm256_extracti128_si256(halves, 1));
        pair = _mm_add_epi64(pair, _mm_srli_si128(pair, 8));
        return static_cast<std::uint64_t>(_mm_cvtsi128_si64(pair));
    } else {
        const auto halves = _mm256_add_epi32(lo, hi);
        auto four = _mm_add_epi32(_mm256_castsi256_si128(halves), _mm256_extracti128_si256(halves, 1));
        four = _mm_add_epi32(four, _mm_srli_si128(four, 8));
        four = _mm_add_epi32(four, _mm_srli_si128(four, 4));
        return static_cast<std::uint32_t>(_mm_cvtsi128_si32(four));
    }
}

// Called for at least one full block. Keep the short path in the caller.
template<class V, class T>
#if defined(_MSC_VER)
__forceinline
#elif defined(__GNUC__)
[[gnu::always_inline]] inline
#endif
T accumulate_integer(const V* p, std::size_t n, T init) {
    constexpr auto w = width<V>;
    constexpr bool wide = sizeof(T) == 8 || sizeof(V) == 1;
    const auto add = [](__m512i a, __m512i b) {
        if constexpr (wide) return _mm512_add_epi64(a, b);
        else return _mm512_add_epi32(a, b);
    };
    const auto block = [](const V* q) {
        return sum_terms<V, T>(_mm512_loadu_si512(q));
    };
    const auto tail = [](const V* q, std::size_t count) {
        return sum_terms<V, T>(load_tail(q, active(count)));
    };
    const auto finish = [init](__m512i lanes) {
        // The low bits agree with every defined sequential integer sum.
        // Add the initial value once, in the unsigned reduction type.
        auto sum = horizontal_sum<wide>(lanes);
        return static_cast<T>(static_cast<decltype(sum)>(init) + sum);
    };
    if (n <= 4 * w) {
        auto sum = block(p);
        if (n >= 2 * w) sum = add(sum, block(p + w));
        if (n >= 3 * w) sum = add(sum, block(p + 2 * w));
        if (n == 4 * w) sum = add(sum, block(p + 3 * w));
        if (n % w) sum = add(sum, tail(p + (n / w) * w, n % w));
        return finish(sum);
    }

    auto a = _mm512_setzero_si512(), b = a, c = a, d = a;
    // On long unaligned ranges, one masked prefix avoids splitting every
    // full-width load across cache lines. Short ranges skip the setup.
    if (n >= 16 * w) {
        const auto address = reinterpret_cast<std::uintptr_t>(p);
        const auto prefix = ((64 - address) & 63) / sizeof(V);
        if (prefix) a = tail(p, prefix);
        p += prefix;
        n -= prefix;
    }
    // Four independent chains already hide the add dependency. Clang's
    // default 32 loads per branch slowed L2-sized inputs on the 9950X3D.
#if defined(__clang__)
#pragma clang loop unroll_count(2)
#endif
    while (n >= 4 * w) {
        a = add(a, block(p));
        b = add(b, block(p + w));
        c = add(c, block(p + 2 * w));
        d = add(d, block(p + 3 * w));
        p += 4 * w;
        n -= 4 * w;
    }
    if (n >= 2 * w) {
        a = add(a, block(p));
        b = add(b, block(p + w));
        p += 2 * w;
        n -= 2 * w;
    }
    if (n >= w) {
        c = add(c, block(p));
        p += w;
        n -= w;
    }
    if (n) d = add(d, tail(p, n));
    return finish(add(add(a, b), add(c, d)));
}

} // namespace vibes::detail
#endif
