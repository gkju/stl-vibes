#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

// The few AVX-512 operations that the sorts need, chosen by the width and the
// signedness of a 16-, 32- or 64-bit key. Without AVX-512 the sorts are std::sort.
#if !defined(VIBES_DISABLE_SIMD) && defined(__AVX512F__) && defined(__AVX512BW__) && defined(__AVX512VL__)
#include <immintrin.h>
#define VIBES_SORT_AVX512 1
#else
#define VIBES_SORT_AVX512 0
#endif

// How a function is compiled: into every caller, as a call of its own, and with
// everything it calls in turn pulled in. The networks consist of many tiny steps,
// and one that stays a call sends all keys through memory.
#if defined(__GNUC__)
#define VIBES_SORT_INLINE [[gnu::always_inline]] inline
#define VIBES_SORT_APART [[gnu::noinline]]
#define VIBES_SORT_FLAT [[gnu::flatten]]
#ifdef __clang__
// Clang flattens only the calls in the function itself, not the calls in those.
#define VIBES_SORT_HERE [[clang::always_inline]]
#else
#define VIBES_SORT_HERE
#endif
#else
#define VIBES_SORT_INLINE inline
#define VIBES_SORT_APART
#define VIBES_SORT_FLAT
#define VIBES_SORT_HERE
#endif

#if VIBES_SORT_AVX512
namespace vibes::detail::sorting {

// One bit per lane.
using bits = std::uint64_t;

template<class T>
inline constexpr std::size_t width = 64 / sizeof(T);

// Compressing 16-bit lanes needs VBMI2.
template<class T>
#ifdef __AVX512VBMI2__
inline constexpr bool can_compress = true;
#else
inline constexpr bool can_compress = sizeof(T) >= 4;
#endif

// The first n lanes, for 1 <= n <= 64.
inline bits active(std::size_t n) { return ~bits{0} >> (64 - n); }

template<class T>
__m512i broadcast(T x) {
    if constexpr (sizeof(T) == 2) return _mm512_set1_epi16(static_cast<short>(x));
    else if constexpr (sizeof(T) == 4) return _mm512_set1_epi32(static_cast<int>(x));
    else return _mm512_set1_epi64(static_cast<long long>(x));
}

// Lanes without a bit in 'mask' read as zero and are never accessed.
template<class T>
__m512i load_tail(const T* from, bits mask) {
    if constexpr (sizeof(T) == 2) return _mm512_maskz_loadu_epi16(static_cast<__mmask32>(mask), from);
    else if constexpr (sizeof(T) == 4) return _mm512_maskz_loadu_epi32(static_cast<__mmask16>(mask), from);
    else return _mm512_maskz_loadu_epi64(static_cast<__mmask8>(mask), from);
}

template<class T>
void masked_store(T* to, bits mask, __m512i v) {
    if constexpr (sizeof(T) == 2) _mm512_mask_storeu_epi16(to, static_cast<__mmask32>(mask), v);
    else if constexpr (sizeof(T) == 4) _mm512_mask_storeu_epi32(to, static_cast<__mmask16>(mask), v);
    else _mm512_mask_storeu_epi64(to, static_cast<__mmask8>(mask), v);
}

// Integer lanes with a < b.
template<class T>
bits below(__m512i a, __m512i b) {
    constexpr bool is_signed = std::is_signed_v<T>;
    if constexpr (sizeof(T) == 2) return is_signed ? _mm512_cmplt_epi16_mask(a, b) : _mm512_cmplt_epu16_mask(a, b);
    else if constexpr (sizeof(T) == 4) return is_signed ? _mm512_cmplt_epi32_mask(a, b) : _mm512_cmplt_epu32_mask(a, b);
    else return is_signed ? _mm512_cmplt_epi64_mask(a, b) : _mm512_cmplt_epu64_mask(a, b);
}

// The larger or the smaller integer of each lane.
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

// The same for the two or more lowest lanes of a small register.
template<bool Max, class T>
__m128i extreme(__m128i a, __m128i b) {
    if constexpr (std::is_signed_v<T>) {
        if constexpr (sizeof(T) == 2) return Max ? _mm_max_epi16(a, b) : _mm_min_epi16(a, b);
        else if constexpr (sizeof(T) == 4) return Max ? _mm_max_epi32(a, b) : _mm_min_epi32(a, b);
        else return Max ? _mm_max_epi64(a, b) : _mm_min_epi64(a, b);
    } else {
        if constexpr (sizeof(T) == 2) return Max ? _mm_max_epu16(a, b) : _mm_min_epu16(a, b);
        else if constexpr (sizeof(T) == 4) return Max ? _mm_max_epu32(a, b) : _mm_min_epu32(a, b);
        else return Max ? _mm_max_epu64(a, b) : _mm_min_epu64(a, b);
    }
}

} // namespace vibes::detail::sorting
#endif // VIBES_SORT_AVX512
