#pragma once

#include "simd.hpp"

#include <cstdint>
#include <cstring>
#include <string_view>

#if defined(__GNUC__) || defined(__clang__)
#define VIBES_TEXT_NOINLINE [[gnu::noinline]]
#define VIBES_TEXT_INLINE [[gnu::always_inline]] inline
#else
#define VIBES_TEXT_NOINLINE
#define VIBES_TEXT_INLINE inline
#endif

// Searches in text. Positions and results are those of std::basic_string_view.
namespace vibes::detail::text {

inline constexpr std::size_t npos = static_cast<std::size_t>(-1);

// Which of the 256 bytes are in a set.
struct bitmap {
    std::uint64_t words[4] = {};
    template<class C>
    constexpr bitmap(const C* set, std::size_t m) {
        for (std::size_t j = 0; j < m; ++j) {
            const auto b = static_cast<unsigned char>(set[j]);
            words[b >> 6] |= std::uint64_t{1} << (b & 63);
        }
    }
    template<class C>
    constexpr bool has(C c) const {
        const auto b = static_cast<unsigned char>(c);
        return words[b >> 6] >> (b & 63) & 1;
    }
};

#if VIBES_AVX512
// First or last of n bytes for which 'test' sets a bit, or npos. 'test' gets up to 64
// bytes and the mask of those that count.
template<bool Last, class C, class F>
std::size_t scan(const C* p, std::size_t n, F test) {
    std::size_t done = 0;
    for (; n - done >= 64; done += 64) {
        const auto at = Last ? n - done - 64 : done;
        if (const bits hits = test(_mm512_loadu_si512(p + at), ~bits{0}))
            return at + (Last ? 63 - std::countl_zero(hits) : std::countr_zero(hits));
    }
    if (done == n) return npos;
    if (n >= 64) { // Overlaps the block before, which needs no mask. What is seen twice did not match.
        const auto at = Last ? 0 : n - 64;
        const bits hits = test(_mm512_loadu_si512(p + at), ~bits{0});
        return hits ? at + (Last ? 63 - std::countl_zero(hits) : std::countr_zero(hits)) : npos;
    }
    const auto live = active(n);
    const bits hits = test(load_tail(p, live), live);
    return hits ? (Last ? 63 - std::countl_zero(hits) : std::countr_zero(hits)) : npos;
}

// The low half of a byte picks a table entry, and bits 4 to 6 pick a bit in that entry.
// The top bit picks the table: the shuffle gives 0 for an index with its top bit set.
struct byte_set {
    __m512i low, high;
    template<class C>
    byte_set(const C* set, std::size_t m) {
        // Built in registers, as a vector load would have to wait for smaller stores.
        std::uint64_t t0 = 0, t1 = 0, t2 = 0, t3 = 0;
        for (std::size_t j = 0; j < m; ++j) {
            const auto b = static_cast<unsigned char>(set[j]);
            const auto bit = std::uint64_t{1} << ((b & 7) * 8 + (b >> 4 & 7));
            const auto part = (b >> 6 & 2) | (b >> 3 & 1);
            t0 |= part == 0 ? bit : 0;
            t1 |= part == 1 ? bit : 0;
            t2 |= part == 2 ? bit : 0;
            t3 |= part == 3 ? bit : 0;
        }
        const auto table = [](std::uint64_t a, std::uint64_t b) {
            return _mm512_broadcast_i32x4(_mm_set_epi64x(static_cast<long long>(b), static_cast<long long>(a)));
        };
        low = table(t0, t1);
        high = table(t2, t3);
    }
    template<bool Not>
    bits test(__m512i v, bits live) const {
        const auto top = _mm512_set1_epi8(static_cast<char>(0x80));
        const auto powers = _mm512_set1_epi64(static_cast<long long>(0x8040201008040201));
        const auto rows = _mm512_or_si512(_mm512_shuffle_epi8(low, v), _mm512_shuffle_epi8(high, _mm512_xor_si512(v, top)));
        const auto column = _mm512_and_si512(_mm512_srli_epi16(v, 4), _mm512_set1_epi8(7));
        const auto bit = _mm512_shuffle_epi8(powers, column);
        return Not ? _mm512_mask_testn_epi8_mask(live, rows, bit) : _mm512_mask_test_epi8_mask(live, rows, bit);
    }
};

// Compared here instead of with memcmp, as a call would push all vectors to memory.
template<class C>
bool same(const C* a, const C* b, std::size_t n) {
    if (n > 64) [[unlikely]]
        for (; n > 64; n -= 64, a += 64, b += 64)
            if (~matches<C>(_mm512_loadu_si512(a), _mm512_loadu_si512(b))) return false;
    const auto live = active(n);
    return !_mm512_mask_cmpneq_epi8_mask(live, load_tail(a, live), load_tail(b, live));
}

template<bool Last, bool Not, class C>
std::size_t scan_set(const C* p, std::size_t n, const C* set, std::size_t m) {
    if (m > 4 && m <= 16 && n <= 128) { // Too short to pay for a table.
        return scan<Last>(p, n, [&](__m512i v, bits live) {
            bits out = _mm512_mask_cmpneq_epi8_mask(live, v, broadcast(set[0]));
            for (std::size_t j = 1; j < m; ++j) out = _mm512_mask_cmpneq_epi8_mask(out, v, broadcast(set[j]));
            return Not ? out : out ^ live;
        });
    }
    if (m > 4) {
        const byte_set table(set, m);
        return scan<Last>(p, n, [&](__m512i v, bits live) { return table.template test<Not>(v, live); });
    }
    // Spaces, line ends and the like: comparing with each is quicker than building a table.
    const auto a = broadcast(set[0]), b = broadcast(set[m / 2]), c = broadcast(set[m - 1]), d = broadcast(set[m > 1]);
    return scan<Last>(p, n, [=](__m512i v, bits live) {
        const auto x = _mm512_min_epu8(_mm512_xor_si512(v, a), _mm512_xor_si512(v, b));
        const auto y = _mm512_min_epu8(_mm512_xor_si512(v, c), _mm512_xor_si512(v, d));
        const auto zero_if_in = _mm512_min_epu8(x, y);
        return Not ? _mm512_mask_test_epi8_mask(live, zero_if_in, zero_if_in)
                   : _mm512_mask_testn_epi8_mask(live, zero_if_in, zero_if_in);
    });
}

// The first or last starting point in 'hits' at which all m bytes match, or npos.
template<bool Last, class C>
std::size_t first_same(const C* block, std::size_t at, bits hits, const C* q, std::size_t m) {
    while (hits) {
        const auto lane = Last ? 63 - std::countl_zero(hits) : std::countr_zero(hits);
        if (m == 2 || same(block + lane + 1, q + 1, m - 2)) return at + lane;
        hits ^= bits{1} << lane;
    }
    return npos;
}

// Compares the first and the last of the m >= 2 bytes at q at up to 64 starting points
// at a time. The rest only needs a look where both match.
struct both_ends {
    __m512i first, last;
    std::size_t gap;
    template<class C>
    both_ends(const C* q, std::size_t m) : first(broadcast(q[0])), last(broadcast(q[m - 1])), gap(m - 1) {}
    template<class C>
    VIBES_TEXT_INLINE bits full(const C* p) const {
        return _mm512_mask_cmpeq_epi8_mask(matches<C>(_mm512_loadu_si512(p), first), _mm512_loadu_si512(p + gap), last);
    }
    template<class C>
    VIBES_TEXT_INLINE bits partial(const C* p, std::size_t n) const {
        const auto live = active(n);
        return _mm512_mask_cmpeq_epi8_mask(_mm512_mask_cmpeq_epi8_mask(live, load_tail(p, live), first), load_tail(p + gap, live), last);
    }
};

// Starting points i to end - 1, from the first on. 'end' is at least 64.
template<class C>
VIBES_TEXT_NOINLINE std::size_t find_between(const C* p, std::size_t i, std::size_t end, const C* q, std::size_t m) {
    const both_ends ends(q, m);
    for (; end - i >= 128; i += 128) {
        const auto a = ends.full(p + i), b = ends.full(p + i + 64);
        if (a | b) {
            if (const auto pos = first_same<false>(p + i, i, a, q, m); pos != npos) return pos;
            if (const auto pos = first_same<false>(p + i + 64, i + 64, b, q, m); pos != npos) return pos;
        }
    }
    // As in scan(), the last block may overlap.
    for (; i < end; i += 64) {
        const auto at = std::min(i, end - 64);
        if (const auto hits = ends.full(p + at))
            if (const auto pos = first_same<false>(p + at, at, hits, q, m); pos != npos) return pos;
    }
    return npos;
}

// Starting points i to count - 1. memchr reads one stream instead of two, so it wins
// while the first byte is rare.
template<class C>
VIBES_TEXT_NOINLINE std::size_t find_far(const C* p, std::size_t i, std::size_t count, const C* q, std::size_t m) {
    while (i < count) {
        const auto next = static_cast<const C*>(std::memchr(p + i, static_cast<unsigned char>(q[0]), count - i));
        if (!next) return npos;
        const auto at = static_cast<std::size_t>(next - p);
        const auto end = std::min<std::size_t>(count, at + (at - i < 1024 ? 8192 : 64));
        if (const auto pos = find_between(p, at, end, q, m); pos != npos) return pos;
        i = end;
    }
    return npos;
}
#endif

template<class C>
std::size_t find(const C* p, std::size_t n, const C* q, std::size_t m) {
#if VIBES_AVX512
    if (m > n) return npos;
    if (m < 2) return std::basic_string_view<C>(p, n).find(q, 0, m);
    const auto count = n - m + 1;
    const both_ends ends(q, m);
    if (count < 64) {
        const auto hits = ends.partial(p, count);
        return hits ? first_same<false>(p, 0, hits, q, m) : npos;
    }
    if (const auto hits = ends.full(p))
        if (const auto pos = first_same<false>(p, 0, hits, q, m); pos != npos) return pos;
    if (count <= 128) {
        const auto hits = ends.full(p + count - 64);
        return hits ? first_same<false>(p + count - 64, count - 64, hits, q, m) : npos;
    }
    const auto pos = find_between(p, 64, std::min<std::size_t>(count, 256), q, m);
    return pos != npos || count <= 256 ? pos : find_far(p, 256, count, q, m);
#else
    return std::basic_string_view<C>(p, n).find(q, 0, m);
#endif
}

// First or last byte that is, or with Not is not, one of the m bytes in 'set'.
template<bool Last, bool Not, class C>
VIBES_TEXT_NOINLINE std::size_t find_of_far(const C* p, std::size_t n, const C* set, std::size_t m) {
#if VIBES_AVX512
    return scan_set<Last, Not>(p, n, set, m);
#else
    const bitmap table(set, m);
    for (std::size_t i = 0; i < n; ++i)
        if (table.has(p[Last ? n - 1 - i : i]) != Not) return Last ? n - 1 - i : i;
    return npos;
#endif
}

template<bool Last, bool Not, class C>
VIBES_TEXT_INLINE std::size_t find_of(const C* p, std::size_t n, const C* set, std::size_t m) {
    if (!n || (!m && !Not)) return npos;
    if (!m) return Last ? n - 1 : 0;
    // Many searches end after a few bytes, as when trimming spaces. There a branch per byte wins.
    const auto a = set[0], b = set[m / 2], c = set[m - 1], d = set[m > 1];
    const auto near = std::min<std::size_t>(n, m <= 4 ? 8 : 0);
    for (std::size_t i = 0; i < near; ++i) {
        const auto at = Last ? n - 1 - i : i;
        const auto x = p[at];
        if (((x == a) | (x == b) | (x == c) | (x == d)) != Not) return at;
    }
    if (near == n) return npos;
    if constexpr (Last) return find_of_far<true, Not>(p, n - near, set, m);
    const auto rest = find_of_far<Last, Not>(p + near, n - near, set, m);
    return rest == npos ? npos : near + rest;
}

// Starts at most at 'from'.
template<class C>
std::size_t rfind(const C* p, std::size_t n, const C* q, std::size_t m, std::size_t from) {
#if VIBES_AVX512
    if (m > n) return npos;
    auto count = std::min(n - m, from) + 1;
    if (!m) return count - 1;
    if (m == 1) return find_of<true, false>(p, count, q, 1);
    for (int i = 0; i < 4; ++i) { // A suffix is often what is searched for.
        --count;
        if (p[count] == q[0] && p[count + m - 1] == q[m - 1] && (m == 2 || same(p + count + 1, q + 1, m - 2))) return count;
        if (!count) return npos;
    }
    const both_ends ends(q, m);
    const auto all = count;
    for (; count >= 64; count -= 64)
        if (const auto hits = ends.full(p + count - 64))
            if (const auto pos = first_same<true>(p + count - 64, count - 64, hits, q, m); pos != npos) return pos;
    if (!count) return npos;
    const auto hits = all >= 64 ? ends.full(p) : ends.partial(p, count); // As in scan().
    return hits ? first_same<true>(p, 0, hits, q, m) : npos;
#else
    return std::basic_string_view<C>(p, n).rfind(q, from, m);
#endif
}

} // namespace vibes::detail::text

#undef VIBES_TEXT_NOINLINE
#undef VIBES_TEXT_INLINE
