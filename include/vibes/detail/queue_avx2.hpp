#pragma once

#include "queue_code.hpp"

#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>

// The vector operations of the priority queue with AVX2, as 'lanes' in run_heap.hpp has them
// for AVX-512. A register holds half as many codes, so a node has twice as many registers.
#if VIBES_VECTOR_QUEUE
#include <immintrin.h>
namespace vibes::detail::queue {

template<class T>
struct avx2 { // lanes of 32 or 64 bits
    static constexpr std::size_t w = 32 / sizeof(T);
    using vec = __m256i;
    static constexpr std::uint64_t sign = std::uint64_t{1} << 63;
    // In registers, bias 64-bit codes once for the signed comparison in every
    // step of the sorting network. AVX2 has unsigned min/max for 32-bit lanes.
    static vec flip(vec v) {
        if constexpr (w == 8) return v;
        else return _mm256_xor_si256(v, _mm256_set1_epi64x(static_cast<long long>(sign)));
    }
    static vec less(vec a, vec b) { return _mm256_cmpgt_epi64(b, a); }
    static vec first(vec a, vec b) {
        if constexpr (w == 8) return _mm256_min_epu32(a, b);
        else return _mm256_blendv_epi8(a, b, less(b, a));
    }
    static vec last(vec a, vec b) {
        if constexpr (w == 8) return _mm256_max_epu32(a, b);
        else return _mm256_blendv_epi8(b, a, less(b, a));
    }
    // All ones in the lanes from 'from' on.
    static vec lanes_from(std::size_t from) {
        static constexpr auto table = [] {
            std::array<T, 2 * w> t{};
            for (std::size_t i = w; i < 2 * w; ++i) t[i] = static_cast<T>(~T{0});
            return t;
        }();
        return _mm256_loadu_si256(reinterpret_cast<const vec*>(table.data() + w - from));
    }
    // Lane i trades places with lane i ^ X.
    template<std::size_t X> static vec swap_lanes(vec v) {
        if constexpr (w == 8) {
            if constexpr (X == 1) return _mm256_shuffle_epi32(v, 0xb1);
            else if constexpr (X == 2) return _mm256_shuffle_epi32(v, 0x4e);
            else if constexpr (X == 3) return _mm256_shuffle_epi32(v, 0x1b);
            else if constexpr (X == 4) return _mm256_permute4x64_epi64(v, 0x4e);
            else return _mm256_permutevar8x32_epi32(v, _mm256_setr_epi32(7, 6, 5, 4, 3, 2, 1, 0));
        } else {
            if constexpr (X == 1) return _mm256_shuffle_epi32(v, 0x4e);
            else if constexpr (X == 2) return _mm256_permute4x64_epi64(v, 0x4e);
            else return _mm256_permute4x64_epi64(v, 0x1b);
        }
    }
    // Of each group of 2 * High lanes, the upper half from b.
    template<std::size_t High> static vec blend(vec a, vec b) {
        if constexpr (w == 8) return _mm256_blend_epi32(a, b, High == 1 ? 0xaa : High == 2 ? 0xcc : 0xf0);
        else return _mm256_blend_epi32(a, b, High == 1 ? 0xcc : 0xf0);
    }
    static vec shift(vec a, vec b) {
        const auto middle = _mm256_permute2x128_si256(a, b, 0x21);
        return _mm256_alignr_epi8(middle, a, sizeof(T));
    }
    static T lowest(vec v) {
        if constexpr (w == 8) return static_cast<T>(_mm256_cvtsi256_si32(v));
        else return static_cast<T>(_mm_cvtsi128_si64(_mm256_castsi256_si128(v))) ^ sign;
    }
    static vec fill(T x) {
        if constexpr (w == 8) return _mm256_set1_epi32(static_cast<int>(x));
        else return _mm256_set1_epi64x(static_cast<long long>(x ^ sign));
    }
    static vec load(const T* p, vec live = _mm256_set1_epi32(-1)) {
        return flip(_mm256_and_si256(_mm256_loadu_si256(reinterpret_cast<const vec*>(p)), live));
    }
    static void store(T* p, vec v) { _mm256_storeu_si256(reinterpret_cast<vec*>(p), flip(v)); }
};

template<class C>
struct avx2_lanes {
    using V = avx2<C>;
    static constexpr std::size_t w = V::w;
    static constexpr C last_code = static_cast<C>(~C{0});
    struct part { C at[w]; };
    using reg = __m256i;
    static C get(const part& p, std::size_t i) { return p.at[i]; }
    static void set(part& p, std::size_t i, C c) { p.at[i] = c; }
    static reg load(const part& p) { return V::load(p.at); }
    static void store(part& p, reg v) { V::store(p.at, v); }
    static reg load_from(const part& p, std::size_t first) { return V::load(p.at, V::lanes_from(first)); }
    static reg fill(C c) { return V::fill(c); }
    static reg fill_from(reg v, std::size_t first, reg x) { return _mm256_blendv_epi8(v, x, V::lanes_from(first)); }
    static C lowest(reg v) { return V::lowest(v); }
    static bool any_before(reg a, reg b) { return !_mm256_testc_si256(_mm256_cmpeq_epi8(V::first(a, b), b), _mm256_set1_epi8(-1)); }
    static reg insert(reg here, reg next, reg x) { return V::last(here, V::first(x, next)); }
    static void exchange(reg& a, reg& b) { const auto low = V::first(a, b); b = V::last(a, b); a = low; }
    static reg shift(reg a, reg b) { return V::shift(a, b); }
    static reg reverse(reg v) { return V::template swap_lanes<w - 1>(v); }
    template<std::size_t X, std::size_t High> static reg exchange_lanes(reg v) {
        const auto other = V::template swap_lanes<X>(v);
        return V::template blend<High>(V::first(v, other), V::last(v, other));
    }
};
template<class C> requires std::derived_from<C, wide>
struct avx2_lanes<C> {
    using half = std::uint64_t;
    using V = avx2<half>;
    static constexpr std::size_t w = 4;
    static constexpr C make(half high, half low) { if constexpr (std::same_as<C, wide>) return {high, low}; else return {{high, low}}; }
    static constexpr C last_code = make(~half{0}, ~half{0});
    struct part { half high[w], low[w]; };
    struct reg { __m256i high, low; };
    static C get(const part& p, std::size_t i) { return make(p.high[i], p.low[i]); }
    static void set(part& p, std::size_t i, C c) { p.high[i] = c.high; p.low[i] = c.low; }
    static reg load(const part& p) { return {V::load(p.high), V::load(p.low)}; }
    static void store(part& p, reg v) { V::store(p.high, v.high); V::store(p.low, v.low); }
    static reg load_from(const part& p, std::size_t first) {
        const auto m = V::lanes_from(first);
        return {V::load(p.high, m), V::load(p.low, m)};
    }
    static reg fill(C c) { return {V::fill(c.high), V::fill(c.low)}; }
    static reg fill_from(reg v, std::size_t first, reg x) { return pick(V::lanes_from(first), v, x); }
    static C lowest(reg v) { return make(V::lowest(v.high), V::lowest(v.low)); }
    static __m256i before(reg a, reg b) {
        if constexpr (!std::same_as<C, wide>) return V::less(a.high, b.high);
        return _mm256_or_si256(V::less(a.high, b.high), _mm256_and_si256(_mm256_cmpeq_epi64(a.high, b.high), V::less(a.low, b.low)));
    }
    static reg pick(__m256i m, reg a, reg b) { return {_mm256_blendv_epi8(a.high, b.high, m), _mm256_blendv_epi8(a.low, b.low, m)}; }
    static bool any_before(reg a, reg b) { const auto m = before(a, b); return !_mm256_testz_si256(m, m); }
    static reg insert(reg here, reg next, reg x) { return pick(before(next, x), pick(before(here, x), here, x), next); }
    static void exchange(reg& a, reg& b) {
        const auto m = before(b, a);
        const auto low = pick(m, a, b);
        b = pick(m, b, a);
        a = low;
    }
    static reg shift(reg a, reg b) { return {V::shift(a.high, b.high), V::shift(a.low, b.low)}; }
    static reg reverse(reg v) { return {V::swap_lanes<3>(v.high), V::swap_lanes<3>(v.low)}; }
    template<std::size_t X, std::size_t High> static reg exchange_lanes(reg v) {
        const reg other{V::swap_lanes<X>(v.high), V::swap_lanes<X>(v.low)};
        if constexpr (!std::same_as<C, wide>) return pick(V::template blend<High>(before(other, v), before(v, other)), v, other);
        const auto upper = V::template blend<High>(_mm256_setzero_si256(), _mm256_set1_epi64x(-1));
        return pick(_mm256_xor_si256(before(other, v), upper), v, other);
    }
};

} // namespace vibes::detail::queue
#endif // VIBES_VECTOR_QUEUE
