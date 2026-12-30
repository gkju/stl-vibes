#pragma once

#include <bit>
#include <cstddef>
#include <cstdint>
#include <type_traits>

// Vectors of 32 or 16 bytes, for processors without AVX-512. With AVX-512 nothing here is
// used, and other headers have their own code for it. A comparison gives a vector with all
// bits of a lane set or clear, which lanes_of() turns into one bit per lane.
//   VIBES_NARROW 32  AVX2, as in -march=x86-64-v3
//   VIBES_NARROW 16  SSE4.2, as in -march=x86-64-v2
//   VIBES_NARROW 0   neither, or AVX-512
#ifndef VIBES_NARROW
#if defined(VIBES_DISABLE_SIMD) || (defined(__AVX512F__) && defined(__AVX512BW__))
#define VIBES_NARROW 0
#elif defined(__AVX2__)
#define VIBES_NARROW 32
#elif defined(__SSE4_2__) && defined(__POPCNT__)
#define VIBES_NARROW 16
#else
#define VIBES_NARROW 0
#endif
#endif

#if VIBES_NARROW
#include <immintrin.h>

namespace vibes::detail::narrow {

#if VIBES_NARROW == 32
using reg = __m256i;
inline reg load(const void* p) noexcept { return _mm256_loadu_si256(static_cast<const __m256i*>(p)); }
inline void store(void* p, reg v) noexcept { _mm256_storeu_si256(static_cast<__m256i*>(p), v); }
#else
using reg = __m128i;
inline reg load(const void* p) noexcept { return _mm_loadu_si128(static_cast<const __m128i*>(p)); }
inline void store(void* p, reg v) noexcept { _mm_storeu_si128(static_cast<__m128i*>(p), v); }
#endif

template<class T>
inline constexpr int width = VIBES_NARROW / static_cast<int>(sizeof(T));

// The integer that stands for a key in a lane.
template<class T>
auto raw(T x) noexcept {
    if constexpr (sizeof(T) == 1) return std::bit_cast<std::int8_t>(x);
    else if constexpr (sizeof(T) == 2) return std::bit_cast<std::int16_t>(x);
    else if constexpr (sizeof(T) == 4) return std::bit_cast<std::int32_t>(x);
    else return std::bit_cast<std::int64_t>(x);
}
template<class T>
reg splat(T x) noexcept {
    const auto v = raw(x);
#if VIBES_NARROW == 32
    if constexpr (sizeof(T) == 1) return _mm256_set1_epi8(v);
    else if constexpr (sizeof(T) == 2) return _mm256_set1_epi16(v);
    else if constexpr (sizeof(T) == 4) return _mm256_set1_epi32(v);
    else return _mm256_set1_epi64x(v);
#else
    if constexpr (sizeof(T) == 1) return _mm_set1_epi8(v);
    else if constexpr (sizeof(T) == 2) return _mm_set1_epi16(v);
    else if constexpr (sizeof(T) == 4) return _mm_set1_epi32(v);
    else return _mm_set1_epi64x(v);
#endif
}

template<class T>
reg equal(reg a, reg b) noexcept {
#if VIBES_NARROW == 32
    if constexpr (std::is_same_v<T, float>) return _mm256_castps_si256(_mm256_cmp_ps(_mm256_castsi256_ps(a), _mm256_castsi256_ps(b), _CMP_EQ_OQ));
    else if constexpr (std::is_same_v<T, double>) return _mm256_castpd_si256(_mm256_cmp_pd(_mm256_castsi256_pd(a), _mm256_castsi256_pd(b), _CMP_EQ_OQ));
    else if constexpr (sizeof(T) == 1) return _mm256_cmpeq_epi8(a, b);
    else if constexpr (sizeof(T) == 2) return _mm256_cmpeq_epi16(a, b);
    else if constexpr (sizeof(T) == 4) return _mm256_cmpeq_epi32(a, b);
    else return _mm256_cmpeq_epi64(a, b);
#else
    if constexpr (std::is_same_v<T, float>) return _mm_castps_si128(_mm_cmpeq_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b)));
    else if constexpr (std::is_same_v<T, double>) return _mm_castpd_si128(_mm_cmpeq_pd(_mm_castsi128_pd(a), _mm_castsi128_pd(b)));
    else if constexpr (sizeof(T) == 1) return _mm_cmpeq_epi8(a, b);
    else if constexpr (sizeof(T) == 2) return _mm_cmpeq_epi16(a, b);
    else if constexpr (sizeof(T) == 4) return _mm_cmpeq_epi32(a, b);
    else return _mm_cmpeq_epi64(a, b);
#endif
}

// Only signed integers can be compared. Flipping the top bit of unsigned ones, and of
// pointers, keeps their order. Both sides of below() must have gone through this.
template<class T>
reg comparable(reg v) noexcept {
    if constexpr (std::is_floating_point_v<T> || std::is_signed_v<T>) return v;
    else {
        using word = std::conditional_t<sizeof(T) == 1, std::uint8_t, std::conditional_t<sizeof(T) == 2, std::uint16_t,
                     std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>>;
        const reg top = splat(static_cast<word>(word{1} << (8 * sizeof(T) - 1)));
#if VIBES_NARROW == 32
        return _mm256_xor_si256(v, top);
#else
        return _mm_xor_si128(v, top);
#endif
    }
}
// Lanes with a < b, or with OrEqual a <= b. A NaN is neither.
template<class T, bool OrEqual = false>
reg below(reg a, reg b) noexcept {
#if VIBES_NARROW == 32
    if constexpr (std::is_same_v<T, float>) return _mm256_castps_si256(_mm256_cmp_ps(_mm256_castsi256_ps(a), _mm256_castsi256_ps(b), OrEqual ? _CMP_LE_OQ : _CMP_LT_OQ));
    else if constexpr (std::is_same_v<T, double>) return _mm256_castpd_si256(_mm256_cmp_pd(_mm256_castsi256_pd(a), _mm256_castsi256_pd(b), OrEqual ? _CMP_LE_OQ : _CMP_LT_OQ));
    else {
        static_assert(!OrEqual); // Swap the operands and invert the answer.
        if constexpr (sizeof(T) == 1) return _mm256_cmpgt_epi8(b, a);
        else if constexpr (sizeof(T) == 2) return _mm256_cmpgt_epi16(b, a);
        else if constexpr (sizeof(T) == 4) return _mm256_cmpgt_epi32(b, a);
        else return _mm256_cmpgt_epi64(b, a);
    }
#else
    if constexpr (std::is_same_v<T, float>) return _mm_castps_si128(OrEqual ? _mm_cmple_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b)) : _mm_cmplt_ps(_mm_castsi128_ps(a), _mm_castsi128_ps(b)));
    else if constexpr (std::is_same_v<T, double>) return _mm_castpd_si128(OrEqual ? _mm_cmple_pd(_mm_castsi128_pd(a), _mm_castsi128_pd(b)) : _mm_cmplt_pd(_mm_castsi128_pd(a), _mm_castsi128_pd(b)));
    else {
        static_assert(!OrEqual);
        if constexpr (sizeof(T) == 1) return _mm_cmpgt_epi8(b, a);
        else if constexpr (sizeof(T) == 2) return _mm_cmpgt_epi16(b, a);
        else if constexpr (sizeof(T) == 4) return _mm_cmpgt_epi32(b, a);
        else return _mm_cmpgt_epi64(b, a);
    }
#endif
}

// One bit for each lane of a comparison of T, the first lane lowest.
template<class T>
std::uint32_t lanes_of(reg m) noexcept {
#if VIBES_NARROW == 32
    if constexpr (sizeof(T) == 8) return static_cast<std::uint32_t>(_mm256_movemask_pd(_mm256_castsi256_pd(m)));
    else if constexpr (sizeof(T) == 4) return static_cast<std::uint32_t>(_mm256_movemask_ps(_mm256_castsi256_ps(m)));
    else if constexpr (sizeof(T) == 2) // Both halves pack into the low 8 bytes of theirs.
        return static_cast<std::uint32_t>(_mm256_movemask_epi8(_mm256_permute4x64_epi64(_mm256_packs_epi16(m, _mm256_setzero_si256()), 0xd8)));
    else return static_cast<std::uint32_t>(_mm256_movemask_epi8(m));
#else
    if constexpr (sizeof(T) == 8) return static_cast<std::uint32_t>(_mm_movemask_pd(_mm_castsi128_pd(m)));
    else if constexpr (sizeof(T) == 4) return static_cast<std::uint32_t>(_mm_movemask_ps(_mm_castsi128_ps(m)));
    else if constexpr (sizeof(T) == 2) return static_cast<std::uint32_t>(_mm_movemask_epi8(_mm_packs_epi16(m, _mm_setzero_si128())));
    else return static_cast<std::uint32_t>(_mm_movemask_epi8(m));
#endif
}

// Halve the lanes of two comparisons and put them side by side. With AVX2 the quarters of
// the result are in the order 0 2 1 3. The very last lane stays the last.
inline reg pack4(reg a, reg b) noexcept { // Lanes of 4 or 8 bytes.
#if VIBES_NARROW == 32
    return _mm256_packs_epi32(a, b);
#else
    return _mm_packs_epi32(a, b);
#endif
}
inline reg pack2(reg a, reg b) noexcept { // Lanes of 2 bytes.
#if VIBES_NARROW == 32
    return _mm256_packs_epi16(a, b);
#else
    return _mm_packs_epi16(a, b);
#endif
}

// One bit for each of N cells, from test(i), which compares the vector that starts at cell
// i. If InOrder is false, only the last bit is sure to be that of its cell.
template<class T, int N, bool InOrder, class Test>
std::uint32_t cells_of(Test test) noexcept {
    constexpr int w = width<T>;
    static_assert(N <= 32);
    if constexpr (N == w) return lanes_of<T>(test(0));
#if VIBES_NARROW == 32
    else if constexpr (sizeof(T) == 2 && N == 2 * w) {
        reg v = pack2(test(0), test(w));
        if constexpr (InOrder) v = _mm256_permute4x64_epi64(v, 0xd8);
        return static_cast<std::uint32_t>(_mm256_movemask_epi8(v));
    } else if constexpr (sizeof(T) == 4 && N == 4 * w) {
        reg v = pack2(pack4(test(0), test(w)), pack4(test(2 * w), test(3 * w)));
        if constexpr (InOrder) v = _mm256_permutevar8x32_epi32(v, _mm256_setr_epi32(0, 4, 1, 5, 2, 6, 3, 7));
        return static_cast<std::uint32_t>(_mm256_movemask_epi8(v));
    } else if constexpr (sizeof(T) == 8 && N == 2 * w && !InOrder) return lanes_of<std::int32_t>(pack4(test(0), test(w)));
#else // Packing keeps the order.
    else if constexpr (sizeof(T) == 2 && N == 2 * w) return static_cast<std::uint32_t>(_mm_movemask_epi8(pack2(test(0), test(w))));
    else if constexpr (sizeof(T) == 4 && N == 4 * w)
        return static_cast<std::uint32_t>(_mm_movemask_epi8(pack2(pack4(test(0), test(w)), pack4(test(2 * w), test(3 * w)))));
    else if constexpr (sizeof(T) == 8 && N == 4 * w)
        return lanes_of<std::int16_t>(pack4(pack4(test(0), test(w)), pack4(test(2 * w), test(3 * w))));
#endif
    else {
        constexpr int half = N / 2;
        return cells_of<T, half, InOrder>(test) | cells_of<T, half, InOrder>([&](int i) { return test(half + i); }) << half;
    }
}

// For each lane whether it is before q, or with Inclusive whether it is not after it, or
// the opposite if inverts is true. Up is the usual order.
template<class T, bool Inclusive, bool Up>
struct before {
    static constexpr bool inverts = Inclusive && !std::is_floating_point_v<T>;
    static reg test(reg v, reg q) noexcept {
        if constexpr (inverts) return Up ? below<T>(q, v) : below<T>(v, q);
        else return Up ? below<T, Inclusive>(v, q) : below<T, Inclusive>(q, v);
    }
};

// Lanes of b where the lanes of m are set, else those of a.
inline reg choose(reg a, reg b, reg m) noexcept {
#if VIBES_NARROW == 32
    return _mm256_blendv_epi8(a, b, m);
#else
    return _mm_blendv_epi8(a, b, m);
#endif
}

#if VIBES_NARROW == 32
// The first n of the lanes of 4 or 8 bytes, 0 <= n <= width. The others are zero, and
// what they would read is not touched.
inline constexpr std::int32_t first_lanes[16] = {-1, -1, -1, -1, -1, -1, -1, -1, 0, 0, 0, 0, 0, 0, 0, 0};
template<class T>
reg load_first(const T* p, int n) noexcept {
    const reg m = load(first_lanes + 8 - n * static_cast<int>(sizeof(T) / 4));
    if constexpr (sizeof(T) == 4) return _mm256_maskload_epi32(reinterpret_cast<const int*>(p), m);
    else return _mm256_maskload_epi64(reinterpret_cast<const long long*>(p), m);
}
#endif

} // namespace vibes::detail::narrow
#endif // VIBES_NARROW
