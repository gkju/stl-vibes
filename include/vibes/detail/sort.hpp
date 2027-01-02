#pragma once

#include "mend.hpp"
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
// knows it can force the slower fallback but not quadratic time.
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
    const auto split = [&](const __m512i& v, [[maybe_unused]] bool last = false) {
        const auto after = O::after(v, pivot);
        const auto count = static_cast<std::size_t>(std::popcount(after));
#if defined(__GNUC__) && !defined(__clang__)
        // Keep the complement in a mask register alongside the popcount's integer copy.
        const auto stay = w == 32 ? _knot_mask32(static_cast<__mmask32>(after))
                        : w == 16 ? _knot_mask16(static_cast<__mmask16>(after)) : ~after;
#else
        const auto stay = ~after;
#endif
        _mm512_storeu_si512(left, compress<T>(v, stay));
        left += w - count;
#if defined(__clang__)
        if (!last) {
            // While two vectors are left, there is room for a whole one at each end. Its
            // keys are turned around, so that those that belong here end at 'right'. The
            // address is known without waiting for the count. The code GCC makes of this
            // takes up to 2.8 times as long as the store below. With few different keys,
            // often none belongs here, and it is faster to skip the store.
            if (!count) return;
            _mm512_storeu_si512(right - w, swap_lanes<T, w - 1>(compress<T>(v, after)));
            right -= count;
            return;
        }
#endif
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
    for (const auto& x : tail) split(x, &x == tail + 3);
    return static_cast<std::size_t>(left - keys);
}

// ---- Fallback, not from the paper ----
//
// Quicksort that answers every lopsided split with a pivot that cannot be bad. So
// a range shrinks by an eighth in at most two rounds, and any input takes
// O(n log n) steps. The heapsort is faster than that on ranges that fit into the
// level 2 cache, and several times slower on ranges beyond the level 3 cache.

struct sampled_pivots {
    static constexpr std::size_t heap_bytes = std::size_t{1} << 20;
    template<class O>
    static typename O::key choose(const typename O::key* keys, std::size_t n, random_bits& random) {
        return choose_pivot<O>(keys, n, random);
    }
};

inline bool lopsided(std::size_t part, std::size_t whole) { return part > whole - whole / 8; }

// The keys before 'less' and those from 'end' on are left to sort. All keys
// between them equal the pivot.
struct split_ends { std::size_t less, end; };

// The pivot has to be one of the keys.
template<class O>
split_ends split(typename O::key* keys, std::size_t n, typename O::key pivot_key, typename O::key* buffer) {
    using T = typename O::key;
    const auto front = partition<O>(keys, n, pivot_key, buffer);
    if (!lopsided(front, n) || front <= base_size<T>) return {front, front};
    // Perhaps most keys equal the pivot. Split them off at the last key before it.
    const auto pivot = splat(pivot_key);
    auto last = splat(order<T, std::same_as<O, order<T, false>>>::last_value());
    bool found = false;
    for (std::size_t i = 0; i < front; i += O::lanes) {
        const auto v = _mm512_loadu_si512(keys + std::min(i, front - O::lanes));
        const auto earlier = O::after(pivot, v);
        last = O::last(last, pick_lanes<T>(last, earlier, lane_numbers<T>(), v));
        found |= earlier != 0;
    }
    if (!found) return {0, front};
    alignas(64) T a[O::lanes];
    _mm512_store_si512(a, last);
    return {partition<O>(keys, front, *std::max_element(a, a + O::lanes, O::before), buffer), front};
}

template<class O, class Pivots>
typename O::key select_key(typename O::key* keys, std::size_t n, std::size_t k, typename O::key* buffer, random_bits& random);

// The median of medians of nine. About 2 in 9 keys or more are not after it, and as
// many are not before it. Reads all keys and moves them around.
template<class O, class Pivots>
typename O::key middle_pivot(typename O::key* keys, std::size_t n, typename O::key* buffer, random_bits& random) {
    constexpr auto w = O::lanes;
    const auto groups = n / (9 * w);
    for (std::size_t g = 0; g < groups; ++g) {
        const auto group = keys + 9 * w * g;
        __m512i v[9];
        repeat<9>([&](auto i) { v[i] = _mm512_loadu_si512(group + i * w); });
        const auto sort3 = [&](int a, int b, int c) {
            O::exchange(v[a], v[b]);
            O::exchange(v[b], v[c]);
            O::exchange(v[a], v[b]);
        };
        sort3(0, 1, 2);
        sort3(3, 4, 5);
        sort3(6, 7, 8);
        sort3(1, 4, 7);
        repeat<9>([&](auto i) { _mm512_storeu_si512(group + i * w, v[i]); });
        // Collect the medians at the front.
        const auto other = _mm512_loadu_si512(keys + g * w);
        _mm512_storeu_si512(keys + g * w, v[4]);
        _mm512_storeu_si512(group + 4 * w, other);
    }
    return select_key<O, Pivots>(keys, groups * w, groups * w / 2, buffer, random);
}

// The key that sorting would put at position k. Takes O(n) steps, since a round
// leaves at most 7/9 of the keys and first selects from 1/9 of them.
template<class O, class Pivots>
typename O::key select_key(typename O::key* keys, std::size_t n, std::size_t k, typename O::key* buffer, random_bits& random) {
    using T = typename O::key;
    for (bool careful = false; n > base_size<T>;) {
        if (careful && n * sizeof(T) <= Pivots::heap_bytes) {
            heap_sort<O>(keys, n);
            return keys[k];
        }
        const auto pivot = careful ? middle_pivot<O, Pivots>(keys, n, buffer, random)
                                   : Pivots::template choose<O>(keys, n, random);
        const auto [less, end] = split<O>(keys, n, pivot, buffer);
        const auto whole = n;
        if (k < less) {
            n = less;
        } else if (k < end) {
            return pivot;
        } else {
            keys += end;
            k -= end;
            n -= end;
        }
        careful = lopsided(n, whole);
    }
    sort_base<O>(keys, n);
    return keys[k];
}

template<class O, class Pivots>
void careful_quicksort(typename O::key* keys, std::size_t n, typename O::key* buffer, random_bits& random) {
    using T = typename O::key;
    for (bool careful = false; n > base_size<T>;) {
        if (careful && n * sizeof(T) <= Pivots::heap_bytes) return heap_sort<O>(keys, n);
        const auto pivot = careful ? middle_pivot<O, Pivots>(keys, n, buffer, random)
                                   : Pivots::template choose<O>(keys, n, random);
        const auto [less, end] = split<O>(keys, n, pivot, buffer);
        // The larger part stays in this loop, which limits the recursion to log n calls.
        const auto whole = n, more = n - end;
        if (less < more) {
            careful_quicksort<O, Pivots>(keys, less, buffer, random);
            keys += end;
            n = more;
        } else {
            careful_quicksort<O, Pivots>(keys + end, more, buffer, random);
            n = less;
        }
        careful = lopsided(n, whole);
    }
    sort_base<O>(keys, n);
}

// For the last parameter of quicksort. Tests replace the sampled pivots.
template<class Pivots = sampled_pivots>
struct careful_fallback {
    template<class O>
    VIBES_SORT_APART static void sort(typename O::key* keys, std::size_t n) {
        alignas(64) typename O::key buffer[buffer_size<typename O::key>];
        random_bits random;
        careful_quicksort<O, Pivots>(keys, n, buffer, random);
    }
};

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
    if constexpr (std::integral<T>) {
        // Reduce both extrema in registers. Preserve the scalar traversal
        // below for floating-point ties and unordered pairs.
        repeat<std::bit_width(O::lanes) - 1>([&](auto i) {
            constexpr auto d = O::lanes >> (i + 1);
            low = O::first(low, swap_lanes<T, d>(low));
            high = O::last(high, swap_lanes<T, d>(high));
        });
    }
    alignas(64) T a[O::lanes], b[O::lanes];
    _mm512_store_si512(a, low);
    _mm512_store_si512(b, high);
    if constexpr (std::integral<T>) return {a[0], b[0]};
    return {*std::min_element(a, a + O::lanes, O::before), *std::max_element(b, b + O::lanes, O::before)};
}

// Needs n > base_size. 'Fallback' takes over when the pivots were so bad that
// quadratic time threatens.
template<class O, class Fallback = careful_fallback<>>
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

template<class O>
struct key_lanes {
    using T = typename O::key;
    static __m512i load(const T* p) { return _mm512_loadu_si512(p); }
    static void store(T* p, __m512i v) { _mm512_storeu_si512(p, v); }
    static std::uint32_t after(__m512i v, T x) { return static_cast<std::uint32_t>(O::after(v, splat(x))); }
    // Of the keys at p, those that belong before the one ahead of them.
    static std::uint32_t falls(const T* p) { return static_cast<std::uint32_t>(O::after(load(p - 1), load(p))); }
};

template<class O, class Fallback = careful_fallback<>>
VIBES_SORT_INLINE void vector_sort(typename O::key* keys, std::size_t n);

template<class O, class Fallback = careful_fallback<>>
VIBES_SORT_APART void sort_long(typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    if (finish_ordered<O>(keys, n)) return;
    using mender = detail::mender<O, key_lanes<O>>;
    if (mender::mostly_rise(keys, n) && mender::mend(keys, n, [](T* some, std::size_t few) { vector_sort<O, Fallback>(some, few); })) return;
    alignas(64) T buffer[buffer_size<T>];
    random_bits random;
    quicksort<O, Fallback>(keys, n, 2 * static_cast<int>(std::bit_width(n) - 1) + 4, buffer, random);
}

// Compiled into the caller, so that sorting a fixed number of keys, as in
// sort(a, a + 3), comes down to the comparators.
template<class O, class Fallback>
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
