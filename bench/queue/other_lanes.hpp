#pragma once

// The priority queue with other instructions, to measure what AVX-512 gives. The design is the same,
// with as many codes in a node. avx2_lanes has the same networks with AVX2 instructions.
// plain_lanes has ordinary loops, which the compiler may vectorise, and merges without
// branches.

#include <vibes/priority_queue.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>

namespace vibes::detail::queue {

// ---- AVX2 ----

template<class T>
struct avx2 { // lanes of 32 or 64 bits
    static constexpr std::size_t w = 32 / sizeof(T);
    using vec = __m256i;
    static vec flip(vec v) { return _mm256_xor_si256(v, _mm256_set1_epi64x(static_cast<long long>(0x8000000000000000u))); }
    static vec less(vec a, vec b) { // unsigned, for 64 bits
        return _mm256_cmpgt_epi64(flip(b), flip(a));
    }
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
        else return static_cast<T>(_mm_cvtsi128_si64(_mm256_castsi256_si128(v)));
    }
    static vec fill(T x) {
        if constexpr (w == 8) return _mm256_set1_epi32(static_cast<int>(x));
        else return _mm256_set1_epi64x(static_cast<long long>(x));
    }
    static vec load(const T* p) { return _mm256_loadu_si256(reinterpret_cast<const vec*>(p)); }
    static void store(T* p, vec v) { _mm256_storeu_si256(reinterpret_cast<vec*>(p), v); }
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
    static reg load_from(const part& p, std::size_t first) { return _mm256_and_si256(load(p), V::lanes_from(first)); }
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
    static constexpr C last_code = lanes<C>::last_code;
    struct part { half high[w], low[w]; };
    struct reg { __m256i high, low; };
    static C get(const part& p, std::size_t i) { return lanes<C>::make(p.high[i], p.low[i]); }
    static void set(part& p, std::size_t i, C c) { p.high[i] = c.high; p.low[i] = c.low; }
    static reg load(const part& p) { return {V::load(p.high), V::load(p.low)}; }
    static void store(part& p, reg v) { V::store(p.high, v.high); V::store(p.low, v.low); }
    static reg load_from(const part& p, std::size_t first) {
        const auto m = V::lanes_from(first);
        return {_mm256_and_si256(V::load(p.high), m), _mm256_and_si256(V::load(p.low), m)};
    }
    static reg fill(C c) { return {V::fill(c.high), V::fill(c.low)}; }
    static reg fill_from(reg v, std::size_t first, reg x) { return pick(V::lanes_from(first), v, x); }
    static C lowest(reg v) { return lanes<C>::make(V::lowest(v.high), V::lowest(v.low)); }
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

// ---- AVX-512, with another way to exchange codes of more than 64 bits ----

// The high halves are exchanged by minimum and maximum, and the low halves follow where the
// high ones changed. Fewer steps depend on each other, but some processors have only one
// unit for 64-bit minimums.
template<class C> struct minimum_lanes : lanes<C> {};
template<class C> requires std::derived_from<C, wide>
struct minimum_lanes<C> : wide_lanes<C> {
    using reg = typename wide_lanes<C>::reg;
    static constexpr bool whole = std::same_as<C, wide>;
    static void exchange(reg& a, reg& b) {
        const auto first = _mm512_min_epu64(a.high, b.high), last = _mm512_max_epu64(a.high, b.high);
        const auto moved = _mm512_cmpneq_epi64_mask(first, a.high);
        auto low_a = _mm512_mask_blend_epi64(moved, a.low, b.low), low_b = _mm512_mask_blend_epi64(moved, b.low, a.low);
        if constexpr (whole) {
            const auto same = _mm512_cmpeq_epi64_mask(a.high, b.high);
            low_a = _mm512_mask_min_epu64(low_a, same, a.low, b.low);
            low_b = _mm512_mask_max_epu64(low_b, same, a.low, b.low);
        }
        a = {first, low_a};
        b = {last, low_b};
    }
    template<std::size_t X, std::size_t High> static reg exchange_lanes(reg v) {
        constexpr __mmask8 upper = High == 1 ? 0xaa : High == 2 ? 0xcc : 0xf0;
        const reg other{sorting::swap_lanes<std::uint64_t, X>(v.high), sorting::swap_lanes<std::uint64_t, X>(v.low)};
        const auto high = _mm512_mask_max_epu64(_mm512_min_epu64(v.high, other.high), upper, v.high, other.high);
        auto low = _mm512_mask_blend_epi64(_mm512_cmpneq_epi64_mask(high, v.high), v.low, other.low);
        if constexpr (whole) {
            const auto best = _mm512_mask_max_epu64(_mm512_min_epu64(v.low, other.low), upper, v.low, other.low);
            low = _mm512_mask_blend_epi64(_mm512_cmpeq_epi64_mask(v.high, other.high), low, best);
        }
        return {high, low};
    }
};

// ---- Plain loops ----

template<class C>
struct plain_lanes {
    static constexpr std::size_t w = 8;
    static constexpr C last_code = lanes<C>::last_code;
    struct part { C at[w]; };
    using reg = part;
    static C get(const part& p, std::size_t i) { return p.at[i]; }
    static void set(part& p, std::size_t i, C c) { p.at[i] = c; }
    static reg load(const part& p) { return p; }
    static void store(part& p, reg v) { p = v; }
    static reg load_from(const part& p, std::size_t first) {
        reg r{};
        for (auto i = first; i < w; ++i) r.at[i] = p.at[i];
        return r;
    }
    static reg fill(C c) { reg r; for (auto& x : r.at) x = c; return r; }
    static reg insert(reg here, reg next, reg x) {
        reg r;
        for (std::size_t i = 0; i < w; ++i) r.at[i] = next.at[i] < x.at[i] ? next.at[i] : here.at[i] < x.at[i] ? x.at[i] : here.at[i];
        return r;
    }
    static reg shift(reg a, reg b) {
        reg r;
        for (std::size_t i = 0; i + 1 < w; ++i) r.at[i] = a.at[i + 1];
        r.at[w - 1] = b.at[0];
        return r;
    }
};
template<class C, std::size_t R>
struct run<plain_lanes<C>, R> {
    using L = plain_lanes<C>;
    static constexpr std::size_t w = L::w, size = R * w;
    struct node { typename L::part p[R]; };
    C v[size];
    static C get(const node& n, std::size_t i) { return n.p[i / w].at[i % w]; }
    static run load(const node& n) { run r; for (std::size_t i = 0; i < size; ++i) r.v[i] = get(n, i); return r; }
    void store(node& n) const { for (std::size_t i = 0; i < size; ++i) n.p[i / w].at[i % w] = v[i]; }
    C lowest() const { return v[0]; }
    void fill_from(std::size_t n, typename L::reg x) { for (; n < size; ++n) v[n] = x.at[0]; }
    void sort() { std::sort(v, v + size); }
    static void merge(run& a, run& b) {
        C both[2 * size];
        const C *x = a.v, *y = b.v, *back_x = a.v + size - 1, *back_y = b.v + size - 1;
        // From both ends, so that neither side runs out.
        for (std::size_t i = 0; i < size; ++i) {
            const bool from_b = *y < *x;
            both[i] = from_b ? *y : *x;
            y += from_b;
            x += !from_b;
            const bool from_a = *back_y < *back_x;
            both[2 * size - 1 - i] = from_a ? *back_x : *back_y;
            back_x -= from_a;
            back_y -= !from_a;
        }
        std::copy(both, both + size, a.v);
        std::copy(both + size, both + 2 * size, b.v);
    }
};

} // namespace vibes::detail::queue
