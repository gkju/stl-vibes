#pragma once

#include "vector_heap.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <utility>

// Vectorised quicksort after Blacher, Giesen, Sanders and Wassenberg, "Vectorized
// and performance-portable Quicksort" (vqsort), https://arxiv.org/abs/2205.05982.
// Written from the paper for AVX-512 only. Section numbers below refer to it.

#if VIBES_SORT_AVX512
namespace vibes::detail::sorting {

// ---- Pivot sampling, section 2.2 ----

// SFC64. The seed is fixed, so equal inputs take equal time. An adversary who
// knows it can force the heapsort fallback but not quadratic time.
struct random_bits {
    std::uint64_t a = 0x9e3779b97f4a7c15, b = 0xbf58476d1ce4e5b9, c = 0x94d049bb133111eb, count = 1;
    std::uint64_t operator()() {
        const auto result = a + b + count++;
        a = b ^ (b >> 11);
        b = c + (c << 3);
        c = std::rotl(c, 24) + result;
        return result;
    }
};

template<class O>
__m512i median(__m512i a, __m512i b, __m512i c) {
    const auto low = O::first(a, c), high = O::last(c, a);
    return O::first(O::last(low, b), high);
}

// Median of medians over nine cache lines at random positions. Every lane works
// on its own sample until one vector is left.
template<class O>
typename O::key choose_pivot(const typename O::key* keys, std::size_t n, random_bits& random) {
    using T = typename O::key;
    const auto chunks = std::min<std::uint64_t>(n / O::lanes, std::numeric_limits<std::uint32_t>::max());
    std::uint64_t pool = 0;
    const auto chunk = [&](int i) {
        pool = i % 2 ? pool >> 32 : random();
        return _mm512_loadu_si512(keys + ((pool & 0xffffffff) * chunks >> 32) * O::lanes);
    };
    __m512i m[3];
    for (int i = 0; i < 3; ++i) {
        const auto a = chunk(3 * i), b = chunk(3 * i + 1), c = chunk(3 * i + 2);
        m[i] = median<O>(a, b, c);
    }
    alignas(64) T sample[O::lanes];
    _mm512_store_si512(sample, median<O>(m[0], m[1], m[2]));
    for (auto left = O::lanes; left >= 3; left /= 3) {
        for (std::size_t i = 0; i < left / 3; ++i) {
            T a = sample[3 * i], b = sample[3 * i + 1], c = sample[3 * i + 2];
            if (O::before(c, a)) std::swap(a, c);
            sample[i] = O::before(b, a) ? a : O::before(c, b) ? c : b;
        }
    }
    return sample[0];
}

// ---- Partition, section 2.1 ----

// Partitioning needs a buffer of this size.
template<class T>
inline constexpr std::size_t buffer_size = base_size<T> + width<T>;

// Move keys that belong after the pivot behind all others and return how many
// stay in front. Needs n > base_size, which leaves two unrolled steps of input.
template<class O>
std::size_t partition(typename O::key* keys, std::size_t n, typename O::key pivot_key,
                      typename O::key* buffer) {
    using T = typename O::key;
    constexpr auto w = O::lanes, step = 4 * w;
    static_assert(base_size<T> >= 2 * step && buffer_size<T> >= step + w);
    const auto pivot = splat(pivot_key);
    T* left = keys;
    T* right = keys + n;

    // Reduce the input to a multiple of the unrolled step. The surplus leaves its
    // later keys in the buffer. Unread keys from the far end fill the hole, and
    // the buffered keys take their place.
    if (const auto surplus = n % step) {
        std::size_t held = 0;
        for (std::size_t i = 0; i < surplus; i += w) {
            const auto live = active(std::min(w, surplus - i));
            const auto v = load_tail(keys + i, live);
            const auto after = O::after(v, pivot) & live, stay = live & ~after;
            const auto count = std::popcount(stay);
            masked_store(left, (bits{1} << count) - 1, compress<T>(v, stay));
            left += count;
            _mm512_storeu_si512(buffer + held, compress<T>(v, after));
            held += static_cast<std::size_t>(std::popcount(after));
        }
        right -= held;
        std::memcpy(left, right, held * sizeof(T));
        std::memcpy(right, buffer, held * sizeof(T));
    }

    // Keys between left and right are neither final nor all unread. The free space
    // on the two sides always adds up to the 2 * step keys held in registers.
    // Reading from the side with less leaves at least one step free on both.
    const auto split = [&](const __m512i& v) {
        const auto after = O::after(v, pivot);
        const auto count = static_cast<std::size_t>(std::popcount(after));
        _mm512_storeu_si512(left, compress<T>(v, ~after));
        left += w - count;
        right -= count;
        // An empty store still costs hundreds of cycles if it reaches into a page
        // without a mapping, and 'right' may stay at the end of the array.
        if (count) masked_store(right, (bits{1} << count) - 1, compress<T>(v, after));
    };
    const auto load = [](const T* p, __m512i (&v)[4]) {
        for (std::size_t i = 0; i < 4; ++i) v[i] = _mm512_loadu_si512(p + i * w);
    };
    __m512i head[4], tail[4], v[4];
    load(left, head);
    load(right - step, tail);
    const T* unread = left + step;
    const T* unread_end = right - step;
    while (unread != unread_end) {
        if (unread - left <= right - unread_end) {
            load(unread, v);
            unread += step;
        } else {
            unread_end -= step;
            load(unread_end, v);
        }
        split(v[0]); split(v[1]); split(v[2]); split(v[3]);
    }
    for (const auto& x : head) split(x);
    for (const auto& x : tail) split(x);
    return static_cast<std::size_t>(left - keys);
}

// ---- Recursion, algorithm 1 ----

template<class O>
std::pair<typename O::key, typename O::key> scan_bounds(const typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    auto low = _mm512_loadu_si512(keys + n - O::lanes), high = low;
    for (std::size_t i = 0; n - i >= O::lanes; i += O::lanes) {
        const auto v = _mm512_loadu_si512(keys + i);
        low = O::first(low, v);
        high = O::last(high, v);
    }
    alignas(64) T a[O::lanes], b[O::lanes];
    _mm512_store_si512(a, low);
    _mm512_store_si512(b, high);
    return {*std::min_element(a, a + O::lanes, O::before), *std::max_element(b, b + O::lanes, O::before)};
}

// Needs n > base_size. 'Fallback' takes over when the pivots were so bad that
// quadratic time threatens.
template<class O, class Fallback = vector_heapsort>
void quicksort(typename O::key* keys, std::size_t n, int depth, typename O::key* buffer, random_bits& random) {
    using T = typename O::key;
    auto pivot = choose_pivot<O>(keys, n, random);
    for (;;) {
        if (depth-- <= 0) return Fallback::template sort<O>(keys, n);
        const auto front = partition<O>(keys, n, pivot, buffer);
        if (front == n) {
            // The pivot was the last key in sort order, perhaps the only one.
            const auto [low, high] = scan_bounds<O>(keys, n);
            if (!O::before(low, high)) return;
            pivot = low;
            continue;
        }
        if (front <= base_size<T>) sort_base<O>(keys, front);
        else quicksort<O, Fallback>(keys, front, depth, buffer, random);
        keys += front;
        n -= front;
        if (n <= base_size<T>) return sort_base<O>(keys, n);
        pivot = choose_pivot<O>(keys, n, random);
    }
}

template<class O, class Fallback = vector_heapsort>
VIBES_SORT_APART void sort_long(typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    if (finish_ordered<O>(keys, n)) return;
    alignas(64) T buffer[buffer_size<T>];
    random_bits random;
    quicksort<O, Fallback>(keys, n, 2 * static_cast<int>(std::bit_width(n) - 1) + 4, buffer, random);
}

// Compiled into the caller, so that sorting a fixed number of keys, as in
// sort(a, a + 3), comes down to the comparators.
template<class O, class Fallback = vector_heapsort>
VIBES_SORT_INLINE void vector_sort(typename O::key* keys, std::size_t n) {
#if defined(__GNUC__)
    if (__builtin_constant_p(n)) {
        if (n < 2) return;
        if (n == 2) return sort_exactly<O, 2>(keys);
        if (n == 3) return sort_exactly<O, 3>(keys);
        if (n == 4) return sort_exactly<O, 4>(keys);
        if (n == 5) return sort_exactly<O, 5>(keys);
        if (n == 6) return sort_exactly<O, 6>(keys);
        if (n == 7) return sort_exactly<O, 7>(keys);
        if (n == 8) return sort_exactly<O, 8>(keys);
    }
#endif
    if (n <= base_size<typename O::key>) sort_base<O>(keys, n);
    else sort_long<O, Fallback>(keys, n);
}

} // namespace vibes::detail::sorting
#endif // VIBES_SORT_AVX512
