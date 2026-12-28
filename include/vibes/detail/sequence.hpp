#pragma once

#include "simd.hpp"

#include <array>
#include <functional>
#include <limits>

#if VIBES_AVX512
namespace vibes::detail {

template<class T>
concept word = std::integral<T> && (sizeof(T) == 4 || sizeof(T) == 8);

template<class F, template<class> class Op, class T>
inline constexpr bool standard_op = std::same_as<F, Op<void>> || std::same_as<F, Op<T>>;

template<class T, class F>
inline constexpr bool lane_operation =
    standard_op<F, std::plus, T> || standard_op<F, std::minus, T> ||
    standard_op<F, std::bit_and, T> || standard_op<F, std::bit_or, T> ||
    standard_op<F, std::bit_xor, T> ||
    (standard_op<F, std::multiplies, T> && (sizeof(T) == 4 || std::same_as<T, double>
#ifdef __AVX512DQ__
                                            || sizeof(T) == 8
#endif
                                            ));

template<class T>
__m512i add_lanes(__m512i a, __m512i b) {
    if constexpr (sizeof(T) == 1) return _mm512_add_epi8(a, b);
    if constexpr (sizeof(T) == 2) return _mm512_add_epi16(a, b);
    if constexpr (sizeof(T) == 4) return _mm512_add_epi32(a, b);
    return _mm512_add_epi64(a, b);
}

template<class T, class F>
__m512i binary_lanes(__m512i a, __m512i b) {
    static_assert(lane_operation<T, F>);
    if constexpr (std::same_as<T, float>) {
        const auto x = _mm512_castsi512_ps(a), y = _mm512_castsi512_ps(b);
        if constexpr (standard_op<F, std::plus, T>) return _mm512_castps_si512(_mm512_add_ps(x, y));
        if constexpr (standard_op<F, std::minus, T>) return _mm512_castps_si512(_mm512_sub_ps(x, y));
        return _mm512_castps_si512(_mm512_mul_ps(x, y));
    } else if constexpr (std::same_as<T, double>) {
        const auto x = _mm512_castsi512_pd(a), y = _mm512_castsi512_pd(b);
        if constexpr (standard_op<F, std::plus, T>) return _mm512_castpd_si512(_mm512_add_pd(x, y));
        if constexpr (standard_op<F, std::minus, T>) return _mm512_castpd_si512(_mm512_sub_pd(x, y));
        return _mm512_castpd_si512(_mm512_mul_pd(x, y));
    }
    if constexpr (standard_op<F, std::plus, T>) return add_lanes<T>(a, b);
    if constexpr (standard_op<F, std::minus, T>) {
        if constexpr (sizeof(T) == 1) return _mm512_sub_epi8(a, b);
        if constexpr (sizeof(T) == 2) return _mm512_sub_epi16(a, b);
        if constexpr (sizeof(T) == 4) return _mm512_sub_epi32(a, b);
        return _mm512_sub_epi64(a, b);
    }
    if constexpr (standard_op<F, std::bit_and, T>) return _mm512_and_si512(a, b);
    if constexpr (standard_op<F, std::bit_or, T>) return _mm512_or_si512(a, b);
    if constexpr (standard_op<F, std::bit_xor, T>) return _mm512_xor_si512(a, b);
#ifdef __AVX512DQ__
    if constexpr (sizeof(T) == 8) return _mm512_mullo_epi64(a, b);
#endif
    return _mm512_mullo_epi32(a, b);
}

template<class T, class F>
inline constexpr bool unary_operation = std::same_as<F, std::identity> ||
    standard_op<F, std::negate, T> || standard_op<F, std::bit_not, T>;

template<class T, class F>
__m512i unary_lanes(__m512i x) {
    static_assert(unary_operation<T, F>);
    if constexpr (standard_op<F, std::negate, T>) {
        // Unary minus flips the sign of zero, unlike subtraction from zero.
        if constexpr (std::floating_point<T>) return _mm512_xor_si512(x, broadcast(-T{0}));
        else return binary_lanes<T, std::minus<>>(_mm512_setzero_si512(), x);
    }
    if constexpr (standard_op<F, std::bit_not, T>) return _mm512_xor_si512(x, _mm512_set1_epi32(-1));
    return x;
}

template<class T, class F>
void transform_blocks(const T* a, T* out, std::size_t n) {
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>)
        _mm512_storeu_si512(out + i, unary_lanes<T, F>(_mm512_loadu_si512(a + i)));
    if (i != n) {
        const auto m = active(n - i);
        masked_store(out + i, m, unary_lanes<T, F>(load_tail(a + i, m)));
    }
}

template<class T>
bool writes_ahead(const T* src, const T* out, std::size_t n) {
    const auto distance = reinterpret_cast<std::uintptr_t>(out) - reinterpret_cast<std::uintptr_t>(src);
    return distance != 0 && distance / sizeof(T) < n;
}

template<class T, class F>
void transform_blocks(const T* a, const T* b, T* out, std::size_t n) {
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>) {
        auto x = binary_lanes<T, F>(_mm512_loadu_si512(a + i), _mm512_loadu_si512(b + i));
        _mm512_storeu_si512(out + i, x);
    }
    if (i != n) {
        const auto m = active(n - i);
        masked_store(out + i, m, binary_lanes<T, F>(load_tail(a + i, m), load_tail(b + i, m)));
    }
}

// Whether counting up from 'first' stays among integers that T holds exactly.
// Then adding a vector's width at once gives the same numbers as adding ones.
template<std::floating_point T>
bool counts_exactly(T first, std::ptrdiff_t n) {
    constexpr auto limit = std::int64_t{1} << std::numeric_limits<T>::digits;
    return first > static_cast<T>(-limit) && first < static_cast<T>(limit) &&
           static_cast<T>(static_cast<std::int64_t>(first)) == first && n <= limit - static_cast<std::int64_t>(first);
}

template<bool Increment, class T>
void generate_blocks(T* out, std::size_t n, T first) {
    const auto add = [](__m512i a, __m512i b) { return binary_lanes<T, std::plus<>>(a, b); };
    auto x = broadcast(first);
    if constexpr (Increment) {
        alignas(64) static constexpr auto offsets = [] {
            std::array<T, width<T>> v{};
            for (std::size_t j = 0; j < v.size(); ++j) v[j] = static_cast<T>(j);
            if constexpr (std::floating_point<T>) v[0] = -T{0}; // keeps a first value of -0
            return v;
        }();
        x = add(x, _mm512_load_si512(offsets.data()));
    }
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>) {
        _mm512_storeu_si512(out + i, x);
        if constexpr (Increment) x = add(x, broadcast(static_cast<T>(width<T>)));
    }
    if (i != n) masked_store(out + i, active(n - i), x);
}

// Set the shorter part aside, if it is short enough, and move the longer one once.
// Not inlined, because the buffer would cost every caller an aligned stack frame.
template<class T>
[[gnu::noinline]] bool rotate_with_buffer(T* p, std::size_t left, std::size_t right) {
    alignas(64) std::byte aside[1024];
    const auto l = left * sizeof(T), r = right * sizeof(T);
    if (std::min(l, r) > sizeof(aside)) return false;
    if (l <= r) {
        std::memcpy(aside, p, l);
        std::memmove(p, p + left, r);
        std::memcpy(p + right, aside, l);
    } else {
        std::memcpy(aside, p + left, r);
        std::memmove(p + right, p, l);
        std::memcpy(p, aside, r);
    }
    return true;
}

template<class T>
__m512i reversed(const T* p) {
    const auto x = _mm512_loadu_si512(p);
    if constexpr (sizeof(T) == 8)
        return _mm512_permutexvar_epi64(_mm512_set_epi64(0,1,2,3,4,5,6,7), x);
    if constexpr (sizeof(T) == 4)
        return _mm512_permutexvar_epi32(_mm512_set_epi32(0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15), x);
    const auto y = _mm512_permutexvar_epi16(_mm512_set_epi16(
        0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31), x);
    if constexpr (sizeof(T) == 1)
        return _mm512_or_si512(_mm512_srli_epi16(y, 8), _mm512_slli_epi16(y, 8));
    return y;
}

} // namespace vibes::detail
#endif
