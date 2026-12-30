#pragma once

#include "simd.hpp"
#include "sort_simd.hpp"
#include <utility>

// Filters and counts under any predicate. The compiler cannot vectorise a filter,
// because the place of each output depends on the earlier answers. It can
// vectorise the predicate alone, so the predicate runs over one block at a time
// and leaves a flag per element. The flags become a mask, and the mask drives the
// same compression as the known comparisons. Each element is still tested once
// and in order.
namespace vibes::detail {

template<class I, class P>
concept block_predicate = lane_range<I> && std::predicate<P&, std::iter_reference_t<I>>;

#if VIBES_AVX512

template<class T>
using flag = std::conditional_t<sizeof(T) == 1, std::uint8_t, std::conditional_t<sizeof(T) == 2, std::uint16_t,
             std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>>;

// Bit j says whether element j of a full vector passes.
template<class I, class P>
bits block_mask(I first, P& pred) {
    using T = std::iter_value_t<I>;
    alignas(64) flag<T> flags[width<T>];
    const auto test = [&](std::size_t j) {
        return static_cast<bool>(pred(first[static_cast<std::iter_difference_t<I>>(j)]));
    };
#if defined(__GNUC__) && !defined(__clang__)
    if constexpr (std::floating_point<T>) {
        // GCC does not compute both sides of a && on floats to store an answer,
        // but it does vectorise a conditional store.
        _mm512_store_si512(flags, _mm512_setzero_si512());
#pragma GCC unroll 1
        for (std::size_t j = 0; j < width<T>; ++j)
            if (test(j)) flags[j] = 1;
    } else {
        // Without the pragma it unrolls short loops before it tries to vectorise them.
#pragma GCC unroll 1
        for (std::size_t j = 0; j < width<T>; ++j) flags[j] = test(j);
    }
#else
    for (std::size_t j = 0; j < width<T>; ++j) flags[j] = test(j);
#endif
    const auto v = _mm512_load_si512(flags);
    if constexpr (sizeof(T) == 1) return _mm512_test_epi8_mask(v, v);
    else if constexpr (sizeof(T) == 2) return _mm512_test_epi16_mask(v, v);
    else if constexpr (sizeof(T) == 4) return _mm512_test_epi32_mask(v, v);
    else return _mm512_test_epi64_mask(v, v);
}

// The same for the first n elements, less than a vector. The answers stay in a
// register, because a wide load would have to wait for narrow stores to retire.
template<class I, class P>
bits block_mask(I first, P& pred, std::size_t n) {
    const auto test = [&](std::size_t j) {
        return bits{static_cast<bool>(pred(first[static_cast<std::iter_difference_t<I>>(j)]))} << j;
    };
    bits mask = 0;
    std::size_t j = 0;
    // Below 16 a loop of constant length lets the compiler ask 8 at once. From 16 on, which
    // only elements of 1 and 2 bytes reach, it finds longer steps in the plain loop.
    if (n >= 8 && (width<std::iter_value_t<I>> <= 16 || n < 16))
        for (; j < 8; ++j) mask |= test(j);
    for (; j < n; ++j) mask |= test(j);
    return mask;
}

// Count at the width of the elements, where a plain loop would widen every
// answer to the width of the result.
template<class I, class P>
std::iter_difference_t<I> count_blocks(I first, I last, P& pred) {
    using T = std::iter_value_t<I>;
    using D = std::iter_difference_t<I>;
    D total = 0;
    for (; last - first >= static_cast<D>(width<T>); first += static_cast<D>(width<T>))
        total += std::popcount(block_mask(first, pred));
    // For the rest GCC is faster with a narrow counter, and Clang with a wide one.
#if defined(__clang__)
    D hits = 0;
#else
    flag<T> hits = 0;
#endif
    for (; first != last; ++first)
        if (pred(*first)) ++hits;
    return total + static_cast<D>(hits);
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
        // While nothing has been removed, the elements are in place already.
        if (keep == active(width<T>) && dest + written == p + i) {
            written += width<T>;
            continue;
        }
        compress(dest + written, keep, _mm512_loadu_si512(p + i));
        written += std::popcount(keep);
    }
    if (i != n) {
        const auto live = active(n - i);
        const auto hits = block_mask(first + static_cast<D>(i), pred, n - i);
        if (const auto keep = Invert ? hits ^ live : hits) {
            if (keep != live || dest + written != p + i) compress(dest + written, keep, load_tail(p + i, live));
            written += std::popcount(keep);
        }
    }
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
    if (i != n) {
        const auto live = active(n - i);
        const auto keep = block_mask(first + static_cast<D>(i), pred, n - i);
        const auto v = load_tail(p + i, live);
        if (keep) compress(yes + accepted, keep, v);
        if (keep != live) compress(no + (i - accepted), keep ^ live, v);
        accepted += std::popcount(keep);
    }
    return accepted;
}

// The lanes in 'keep', then the other ones in 'live'.
template<class T>
__m512i pack_both(bits keep, bits live, __m512i x) {
    const bits drop = live ^ keep, rest = live & ~low_lanes(static_cast<std::size_t>(std::popcount(keep)));
    if constexpr (sizeof(T) == 4)
        return _mm512_mask_expand_epi32(_mm512_maskz_compress_epi32(static_cast<__mmask16>(keep), x), static_cast<__mmask16>(rest),
                                        _mm512_maskz_compress_epi32(static_cast<__mmask16>(drop), x));
    else if constexpr (sizeof(T) == 8)
        return _mm512_mask_expand_epi64(_mm512_maskz_compress_epi64(static_cast<__mmask8>(keep), x), static_cast<__mmask8>(rest),
                                        _mm512_maskz_compress_epi64(static_cast<__mmask8>(drop), x));
#ifdef __AVX512VBMI2__
    else if constexpr (sizeof(T) == 2)
        return _mm512_mask_expand_epi16(_mm512_maskz_compress_epi16(static_cast<__mmask32>(keep), x), static_cast<__mmask32>(rest),
                                        _mm512_maskz_compress_epi16(static_cast<__mmask32>(drop), x));
    else return _mm512_mask_expand_epi8(_mm512_maskz_compress_epi8(keep, x), rest, _mm512_maskz_compress_epi8(drop, x));
#endif
}

// Partition 8 elements or more in place, up to two vectors. They fit in registers, so nothing is
// lost by writing over them, and the order is kept. Vector code wants an aligned frame and saved
// registers. In functions of its own it leaves short ranges without that cost, and Clang finds
// more vector instructions if they are separate.
template<class I, class P>
VIBES_SORT_APART std::size_t partition_one(I first, std::size_t n, P pred) {
    using T = std::iter_value_t<I>;
    T* p = std::to_address(first);
    const auto keep = block_mask(first, pred, n), live = active(n);
    put_back(p, n, pack_both<T>(keep, live, load_tail(p, live)));
    return static_cast<std::size_t>(std::popcount(keep));
}

template<class I, class P>
VIBES_SORT_APART std::size_t partition_two(I first, std::size_t n, P pred) {
    using T = std::iter_value_t<I>;
    constexpr auto w = width<T>;
    T* p = std::to_address(first);
    const auto keep0 = block_mask(first, pred), drop0 = keep0 ^ active(w);
    const auto v0 = _mm512_loadu_si512(p);
    if (n == w) {
        _mm512_storeu_si512(p, pack_both<T>(keep0, active(w), v0));
        return static_cast<std::size_t>(std::popcount(keep0));
    }
    const auto n1 = n - w;
    const auto second = first + static_cast<std::iter_difference_t<I>>(w);
    const auto keep1 = n1 == w ? block_mask(second, pred) : block_mask(second, pred, n1), drop1 = keep1 ^ active(n1);
    const auto v1 = load_tail(p + w, active(n1));
    const auto put = [&](bits mask, __m512i v) {
        if (mask) compress(p, mask, v);
        p += std::popcount(mask);
    };
    put(keep0, v0);
    put(keep1, v1);
    put(drop0, v0);
    put(drop1, v1);
    return static_cast<std::size_t>(std::popcount(keep0) + std::popcount(keep1));
}

template<class I, class P>
std::size_t partition_short(I first, std::size_t n, P&& pred) {
    return n < width<std::iter_value_t<I>> ? partition_one(first, n, std::move(pred)) : partition_two(first, n, std::move(pred));
}

// Partition in place, without keeping the order. Reading the first and the last
// vector leaves room for two vectors. Each step reads from the end with less room,
// so both ends can then take whatever the predicate sends there. An exception from the
// predicate leaves up to two vectors of elements lost and as many repeated.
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
    // Fewer than w elements are left.
    if (const auto count = r - l) {
        const auto live = active(count);
        const auto keep = block_mask(first + static_cast<D>(l), pred, count);
        const auto rest = load_tail(p + l, live);
        if (keep) compress(p + to, keep, rest);
        to += std::popcount(keep);
        from -= count - std::popcount(keep);
        if (keep != live) compress(p + from, keep ^ live, rest);
    }
    place(left, left_mask);
    place(right, right_mask);
    return to;
}

#elif VIBES_NARROW == 32

// Bit j says whether element j of a vector passes. The loop has the width of a vector, so
// that the compiler can test all at once.
template<class I, class P>
std::uint32_t block_mask(I first, P& pred) {
    using T = std::iter_value_t<I>;
    using D = std::iter_difference_t<I>;
    using flag = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
    constexpr int w = narrow::width<T>;
    alignas(32) flag flags[w];
#if defined(__GNUC__) && !defined(__clang__)
    // See the version for AVX-512.
    if constexpr (std::floating_point<T>) {
        narrow::store(flags, _mm256_setzero_si256());
#pragma GCC unroll 1
        for (int j = 0; j < w; ++j)
            if (pred(first[static_cast<D>(j)])) flags[j] = ~flag{0};
    } else {
#pragma GCC unroll 1
        for (int j = 0; j < w; ++j) flags[j] = flag{0} - static_cast<bool>(pred(first[static_cast<D>(j)]));
    }
#else
    for (int j = 0; j < w; ++j) flags[j] = flag{0} - static_cast<bool>(pred(first[static_cast<D>(j)]));
#endif
    return narrow::lanes_of<T>(narrow::load(flags));
}

// Count elements of one or two bytes in lanes of their own size, for as long as those last.
template<class I, class P>
std::iter_difference_t<I> count_blocks(I first, I last, P& pred) {
    using D = std::iter_difference_t<I>;
    using lane = std::conditional_t<sizeof(std::iter_value_t<I>) == 1, std::uint8_t, std::uint16_t>;
    constexpr D most = sizeof(lane) == 1 ? 224 : 4096;
    D total = 0;
    while (first != last) {
        const D n = std::min(most, last - first);
        lane hits = 0;
        for (D i = 0; i != n; ++i) hits = static_cast<lane>(hits + static_cast<bool>(pred(first[i])));
        total += hits;
        first += n;
    }
    return total;
}

template<bool Invert, class I, class P>
[[gnu::noinline]] std::size_t filter_long(I first, std::size_t n, std::iter_value_t<I>* dest, P& pred) {
    using T = std::iter_value_t<I>;
    using D = std::iter_difference_t<I>;
    constexpr std::size_t w = narrow::width<T>;
    const T* p = std::to_address(first);
    kept_elements<T> kept(dest);
    std::size_t i = 0;
    for (; n - i >= w; i += w) {
        const auto keep = block_mask(first + static_cast<D>(i), pred) ^ (Invert ? (1u << w) - 1 : 0);
        kept.put(narrow::load(p + i), keep);
    }
    for (; i != n; ++i) {
        const bool keep = static_cast<bool>(pred(first[static_cast<D>(i)])) != Invert;
        kept.put_one(p[i], keep);
    }
    return kept.finish();
}
template<bool Invert, class I, class P>
std::size_t filter_blocks(I first, std::size_t n, std::iter_value_t<I>* dest, P& pred) {
    using T = std::iter_value_t<I>;
    using D = std::iter_difference_t<I>;
    constexpr std::size_t w = narrow::width<T>;
    const T* p = std::to_address(first);
    if (dest == p)
        return keep_here(dest, n, 0, [&](std::size_t i) { return block_mask(first + static_cast<D>(i), pred) ^ (Invert ? (1u << w) - 1 : 0); },
                         [&](std::size_t i) { return static_cast<bool>(pred(first[static_cast<D>(i)])) != Invert; });
    if (n > 64) return filter_long<Invert>(first, n, dest, pred);
    std::uint64_t yes = 0;
    std::size_t i = 0;
    for (; n - i >= w; i += w) yes |= std::uint64_t{block_mask(first + static_cast<D>(i), pred)} << i;
    for (; i != n; ++i) yes |= std::uint64_t{static_cast<bool>(pred(first[static_cast<D>(i)]))} << i;
    return narrow::copy_named(p, Invert ? yes ^ ~std::uint64_t{0} >> (64 - n) : yes, dest);
}

#endif
} // namespace vibes::detail
