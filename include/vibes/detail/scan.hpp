#pragma once

#include "accumulate.hpp"
#include "sequence.hpp"

#if VIBES_AVX512
namespace vibes::detail {

template<word T>
T dot_product(const T* a, const T* b, std::size_t n, T init) {
    constexpr auto w = width<T>;
    using op = std::multiplies<>;
    const auto product = [&](std::size_t i) {
        return binary_lanes<T, op>(_mm512_loadu_si512(a + i), _mm512_loadu_si512(b + i));
    };
    auto x = _mm512_setzero_si512(), y = x, z = x, t = x;
    std::size_t i = 0;
    for (; n - i >= 4 * w; i += 4 * w) {
        x = add_lanes<T>(x, product(i));
        y = add_lanes<T>(y, product(i + w));
        z = add_lanes<T>(z, product(i + 2 * w));
        t = add_lanes<T>(t, product(i + 3 * w));
    }
    auto sum = add_lanes<T>(add_lanes<T>(x, y), add_lanes<T>(z, t));
    for (; n - i >= w; i += w) sum = add_lanes<T>(sum, product(i));
    if (i != n) {
        const auto m = active(n - i);
        sum = add_lanes<T>(sum, binary_lanes<T, op>(load_tail(a + i, m), load_tail(b + i, m)));
    }
    const auto total = horizontal_sum<sizeof(T) == 8>(sum);
    return static_cast<T>(static_cast<std::make_unsigned_t<T>>(init) + total);
}

// Shift across the entire ZMM, including the 128-bit lane boundaries.
template<int D, word T>
__m512i shift_in(__m512i x, __m512i prev) {
    if constexpr (sizeof(T) == 4) return _mm512_alignr_epi32(x, prev, 16 - D);
    else return _mm512_alignr_epi64(x, prev, 8 - D);
}

template<word T>
void differences(const T* a, T* out, std::size_t n) {
    auto prev = _mm512_setzero_si512();
    const auto block = [&](__m512i x) {
        const auto d = binary_lanes<T, std::minus<>>(x, shift_in<1, T>(x, prev));
        prev = x; // Save the original predecessor even for in-place output.
        return d;
    };
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>)
        _mm512_storeu_si512(out + i, block(_mm512_loadu_si512(a + i)));
    if (i != n) {
        const auto mask = active(n - i);
        masked_store(out + i, mask, block(load_tail(a + i, mask)));
    }
}

template<bool Exclusive, word T>
void prefix_sum(const T* a, T* out, std::size_t n, T init) {
    const auto zero = _mm512_setzero_si512();
    auto carry = broadcast(init);
    const auto block = [&](__m512i x) {
        // Compute local prefixes independently. Only the sum of the last
        // lanes lies on the dependency chain between successive blocks.
        x = add_lanes<T>(x, shift_in<1, T>(x, zero));
        x = add_lanes<T>(x, shift_in<2, T>(x, zero));
        x = add_lanes<T>(x, shift_in<4, T>(x, zero));
        if constexpr (sizeof(T) == 4) x = add_lanes<T>(x, shift_in<8, T>(x, zero));
        const auto result = add_lanes<T>(carry, Exclusive ? shift_in<1, T>(x, zero) : x);
        if constexpr (sizeof(T) == 4)
            carry = add_lanes<T>(carry, _mm512_permutexvar_epi32(_mm512_set1_epi32(15), x));
        else
            carry = add_lanes<T>(carry, _mm512_permutexvar_epi64(_mm512_set1_epi64(7), x));
        return result;
    };
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>)
        _mm512_storeu_si512(out + i, block(_mm512_loadu_si512(a + i)));
    if (i != n) {
        const auto mask = active(n - i);
        masked_store(out + i, mask, block(load_tail(a + i, mask)));
    }
}

} // namespace vibes::detail
#endif
