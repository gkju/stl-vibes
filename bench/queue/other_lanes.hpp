#pragma once

// The priority queue with other instructions, to measure what AVX-512 gives. The design is the same,
// with as many codes in a node. The AVX2 version is in detail/queue_avx2.hpp. plain_lanes has ordinary loops, which the compiler may vectorise, and merges without
// branches.

#include <vibes/priority_queue.hpp>
#include <vibes/detail/queue_avx2.hpp>

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <cstdint>

namespace vibes::detail::queue {

// ---- AVX-512, with another way to exchange codes of more than 64 bits ----

// The high halves are exchanged by minimum and maximum, and the low halves follow where the
// high ones changed. Fewer steps depend on each other, but some processors have only one
// unit for 64-bit minimums.
template<class C> struct minimum_lanes : lanes<C> {};
#if VIBES_SORT_AVX512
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
#endif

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
