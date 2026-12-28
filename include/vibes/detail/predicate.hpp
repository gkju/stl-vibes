#pragma once

#include "simd.hpp"

#include <array>

// Filters and counts under any predicate. The compiler cannot vectorise a filter,
// because the place of each output depends on the earlier answers. It can
// vectorise the predicate alone, so the predicate runs over one block at a time
// and leaves a flag per element. The flags become a mask, and the mask drives the
// same compression as the known comparisons. Each element is still tested once
// and in order.
namespace vibes::detail {

#if VIBES_AVX512

template<class T>
using flag = std::conditional_t<sizeof(T) == 1, std::uint8_t, std::conditional_t<sizeof(T) == 2, std::uint16_t,
             std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>>;

template<class I, class P>
concept block_predicate = lane_range<I> && std::predicate<P&, std::iter_reference_t<I>>;

// The answers for one full vector starting at 'first'.
template<class I, class P>
bits block_mask(I first, P& pred) {
    using T = std::iter_value_t<I>;
    alignas(64) flag<T> flags[width<T>];
    const auto test = [&](std::size_t j) {
        return static_cast<bool>(pred(first[static_cast<std::iter_difference_t<I>>(j)]));
    };
#if defined(__GNUC__) && !defined(__clang__)
    // GCC vectorises a conditional store, but not always a stored answer: that
    // needs both sides of a && to be safe to compute. Without the pragma it
    // unrolls short loops before it tries to vectorise them.
    _mm512_store_si512(flags, _mm512_setzero_si512());
#pragma GCC unroll 1
    for (std::size_t j = 0; j < width<T>; ++j)
        if (test(j)) flags[j] = 1;
#else
    for (std::size_t j = 0; j < width<T>; ++j) flags[j] = test(j);
#endif
    const auto v = _mm512_load_si512(flags);
    if constexpr (sizeof(T) == 1) return _mm512_test_epi8_mask(v, v);
    else if constexpr (sizeof(T) == 2) return _mm512_test_epi16_mask(v, v);
    else if constexpr (sizeof(T) == 4) return _mm512_test_epi32_mask(v, v);
    else return _mm512_test_epi64_mask(v, v);
}

template<class I, class P>
std::size_t count_blocks(I first, std::size_t n, P& pred) {
    using T = std::iter_value_t<I>;
    using D = std::iter_difference_t<I>;
    std::size_t total = 0, i = 0;
    for (; n - i >= width<T>; i += width<T>)
        total += std::popcount(block_mask(first + static_cast<D>(i), pred));
    for (; i < n; ++i) total += static_cast<bool>(pred(first[static_cast<D>(i)]));
    return total;
}

// Keep the elements whose answer differs from Invert. For removal in place the
// output starts at the input, and never passes it.
template<bool Invert, class I, class P>
std::size_t filter_blocks(I first, std::size_t n, std::iter_value_t<I>* dest, P& pred) {
    using T = std::iter_value_t<I>;
    using D = std::iter_difference_t<I>;
    const T* p = std::to_address(first);
    std::size_t written = 0, i = 0;
    for (; n - i >= width<T>; i += width<T>) {
        const auto hits = block_mask(first + static_cast<D>(i), pred);
        const auto keep = Invert ? hits ^ active(width<T>) : hits;
        // An output with no room at all may be a null pointer.
        if (!keep) continue;
        compress(dest + written, keep, _mm512_loadu_si512(p + i));
        written += std::popcount(keep);
    }
    for (; i < n; ++i)
        if (static_cast<bool>(pred(first[static_cast<D>(i)])) != Invert) dest[written++] = p[i];
    return written;
}

// Send accepted elements to 'yes' and the others to 'no', both in order.
template<class I, class P>
std::size_t split_blocks(I first, std::size_t n, std::iter_value_t<I>* yes, std::iter_value_t<I>* no, P& pred) {
    using T = std::iter_value_t<I>;
    using D = std::iter_difference_t<I>;
    const T* p = std::to_address(first);
    std::size_t accepted = 0, i = 0;
    for (; n - i >= width<T>; i += width<T>) {
        const auto keep = block_mask(first + static_cast<D>(i), pred);
        const auto drop = keep ^ active(width<T>);
        const auto v = _mm512_loadu_si512(p + i);
        if (keep) compress(yes + accepted, keep, v);
        if (drop) compress(no + (i - accepted), drop, v);
        accepted += std::popcount(keep);
    }
    for (; i < n; ++i) {
        const T x = p[i];
        if (pred(first[static_cast<D>(i)])) yes[accepted++] = x;
        else no[i - accepted] = x;
    }
    return accepted;
}

// Partition in place, without keeping the order. Reading the first and the last
// vector leaves room for two vectors. Each step reads from the end with less room,
// so both ends can then take whatever the predicate sends there.
template<class I, class P>
std::size_t partition_blocks(I first, std::size_t n, P& pred) {
    using T = std::iter_value_t<I>;
    using D = std::iter_difference_t<I>;
    constexpr auto w = width<T>;
    T* p = std::to_address(first);
    // The predicate sees elements in place, so test the ends before they move.
    const auto left_mask = block_mask(first, pred), right_mask = block_mask(first + static_cast<D>(n - w), pred);
    const auto left = _mm512_loadu_si512(p), right = _mm512_loadu_si512(p + n - w);
    std::size_t l = w, r = n - w, to = 0, from = n;
    const auto place = [&](__m512i v, bits keep) {
        const auto count = static_cast<std::size_t>(std::popcount(keep));
        if (keep) compress(p + to, keep, v);
        to += count;
        from -= w - count;
        if (count != w) compress(p + from, keep ^ active(w), v);
    };
    while (r - l >= w) {
        std::size_t at;
        if (l - to <= from - r) {
            at = l;
            l += w;
        } else {
            r -= w;
            at = r;
        }
        const auto keep = block_mask(first + static_cast<D>(at), pred);
        place(_mm512_loadu_si512(p + at), keep);
    }
    // Fewer than w elements are left. Copy them out, which joins the free room.
    std::array<T, w> rest;
    const auto count = r - l;
    bits answers = 0;
    for (std::size_t j = 0; j < count; ++j) {
        rest[j] = p[l + j];
        answers |= bits{static_cast<bool>(pred(first[static_cast<D>(l + j)]))} << j;
    }
    for (std::size_t j = 0; j < count; ++j) {
        if (answers >> j & 1) p[to++] = rest[j];
        else p[--from] = rest[j];
    }
    place(left, left_mask);
    place(right, right_mask);
    return to;
}

#endif
} // namespace vibes::detail
