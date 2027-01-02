#pragma once

#include "mend.hpp"
#include "narrow_algorithms.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>

// Quicksort with AVX2 for keys of 4 and 8 bytes, with the same plan as the one with
// AVX-512 in sort.hpp: partition around a sampled pivot, and finish short ranges with
// sorting networks. Partitioning moves lanes with a table of all masks.

#if VIBES_NARROW == 32
#if defined(__GNUC__) || defined(__clang__)
#define VIBES_LAMBDA_INLINE __attribute__((always_inline))
#else
#define VIBES_LAMBDA_INLINE
#endif
namespace vibes::detail::narrow {

template<class T, bool Down>
struct order {
    using key = T;
    static constexpr std::size_t lanes = width<T>;
    static constexpr T last_value() noexcept {
        using lim = std::numeric_limits<T>;
        if constexpr (lim::has_infinity) return Down ? -lim::infinity() : lim::infinity();
        else return Down ? lim::min() : lim::max();
    }
    static constexpr bool before(T a, T b) noexcept { return Down ? b < a : a < b; }
    // The same as an object, because the library would call a function through a pointer.
    struct by { constexpr bool operator()(T a, T b) const noexcept { return before(a, b); } };
    static reg first(reg a, reg b) noexcept { return extreme<Down, T>(a, b); }
    static reg last(reg a, reg b) noexcept { return extreme<!Down, T>(a, b); }
    // The operands of last() are swapped, so that of two zeros with different signs both stay.
    static void exchange(reg& a, reg& b) noexcept {
        if constexpr (std::is_integral_v<T> && sizeof(T) == 8) {
            const reg x = comparable<T>(a), y = comparable<T>(b), swap = Down ? below<T>(x, y) : below<T>(y, x);
            const reg low = choose(a, b, swap);
            b = choose(b, a, swap);
            a = low;
        } else {
            const reg low = first(a, b);
            b = last(b, a);
            a = low;
        }
    }
};

// Keys that belong strictly after the pivot go right.
template<class O>
struct after_pivot {
    using T = typename O::key;
    static constexpr bool down = O::before(T{1}, T{0});
    T pivot;
    reg value;
    explicit after_pivot(T p) noexcept : pivot(p), value(comparable<T>(splat(p))) {}
    std::uint32_t operator()(const T*, reg v) const noexcept {
        v = comparable<T>(v);
        return lanes_of<T>(down ? below<T>(v, value) : below<T>(value, v));
    }
    bool operator()(const T* x) const noexcept { return O::before(pivot, *x); }
    // Those that belong strictly before it.
    std::uint32_t ahead(reg v) const noexcept {
        v = comparable<T>(v);
        return lanes_of<T>(down ? below<T>(value, v) : below<T>(v, value));
    }
};

// Move the elements for which right() says yes behind all others and return how many stay
// in front. right(p, v) answers for the vector v that is at p, and right(p) for one element.
// Reading four vectors at a time leaves one guess for each of them from which end to read.
// The free space on both sides always adds up to the vectors held in registers.
template<std::size_t K, class T, class Right>
std::size_t partition_by(T* const keys, const std::size_t n, Right& right) {
    constexpr std::size_t w = width<T>, step = K * w;
    std::size_t to = 0, from = n;
    const auto place = [keys](reg v, std::uint32_t goes, std::size_t& front, std::size_t& back) VIBES_LAMBDA_INLINE {
        const reg sorted = gather_lanes<T>(v, goes ^ ((1u << w) - 1));
        const auto count = static_cast<std::size_t>(std::popcount(goes));
        store(keys + front, sorted);
        store(keys + back - w, sorted);
        front += w - count;
        back -= count;
    };
    // The answers come before anything moves, as right() may look at the elements.
    const auto read = [keys, &right](std::size_t at, reg (&into)[K], std::uint32_t (&answer)[K]) VIBES_LAMBDA_INLINE {
        for (std::size_t i = 0; i < K; ++i) {
            into[i] = load(keys + at + i * w);
            answer[i] = right(static_cast<const T*>(keys + at + i * w), into[i]);
        }
    };
    reg head[K], tail[K], v[K];
    std::uint32_t head_goes[K], tail_goes[K], goes[K];
    read(0, head, head_goes);
    read(n - step, tail, tail_goes);
    std::size_t l = step, r = n - step;
    while (r - l >= step) {
        std::size_t at = l;
        if (l - to <= from - r) l += step;
        else {
            at = r -= step;
#if defined(__GNUC__)
            asm volatile(""); // Keep the branch. Without a guess, each step waits for the last.
#endif
        }
        read(at, v, goes);
        for (std::size_t i = 0; i < K; ++i) place(v[i], goes[i], to, from);
    }
    // Less than K vectors are left. The free space on both sides is still that of 2 K.
    T rest[step];
    bool rest_goes[step];
    const std::size_t left = r - l;
    for (std::size_t i = 0; i < left; ++i) rest_goes[i] = right(static_cast<const T*>(keys + l + i));
    std::memcpy(rest, keys + l, left * sizeof(T));
    for (std::size_t i = 0; i < left; ++i) {
        keys[to] = rest[i];
        keys[from - 1] = rest[i];
        to += !rest_goes[i];
        from -= rest_goes[i];
    }
    for (std::size_t i = 0; i < K; ++i) place(head[i], head_goes[i], to, from);
    for (std::size_t i = 0; i < K; ++i) place(tail[i], tail_goes[i], to, from);
    return to;
}
template<class T, class Right>
std::size_t partition(T* keys, std::size_t n, Right&& right) {
    if (n >= 8 * width<T>) return partition_by<4>(keys, n, right);
    return partition_by<1>(keys, n, right);
}

// ---- Sorting networks for short ranges ----

template<class T>
inline constexpr std::size_t base_size = 8 * width<T>;

// Lanes in the opposite order.
template<class T>
reg reversed(reg v) noexcept {
    if constexpr (sizeof(T) == 8) return _mm256_permute4x64_epi64(v, 0x1b);
    else return _mm256_permutevar8x32_epi32(v, _mm256_setr_epi32(7, 6, 5, 4, 3, 2, 1, 0));
}
// Compare lane i with lane i ^ X, where X is below a half vector. The lanes named by High
// keep the later key.
template<class O, int X>
[[gnu::always_inline]] inline reg exchange_lanes(reg v) noexcept {
    using T = typename O::key;
    if constexpr (sizeof(T) == 8) {
        static_assert(X == 1);
        const reg s = _mm256_shuffle_epi32(v, 0x4e);
        return _mm256_blend_epi32(O::first(v, s), O::last(v, s), 0xcc);
    } else if constexpr (X == 1) {
        const reg s = _mm256_shuffle_epi32(v, 0xb1);
        return _mm256_blend_epi32(O::first(v, s), O::last(v, s), 0xaa);
    } else if constexpr (X == 2) {
        const reg s = _mm256_shuffle_epi32(v, 0x4e);
        return _mm256_blend_epi32(O::first(v, s), O::last(v, s), 0xcc);
    } else {
        static_assert(X == 3);
        const reg s = _mm256_shuffle_epi32(v, 0x1b);
        return _mm256_blend_epi32(O::first(v, s), O::last(v, s), 0xcc);
    }
}
// Lane i with the lane as far from the other end if Mirror is set, else half a vector away.
template<class O, bool Mirror>
[[gnu::always_inline]] inline reg exchange_halves(reg v) noexcept {
    using T = typename O::key;
    const reg s = Mirror ? reversed<T>(v) : _mm256_permute2x128_si256(v, v, 1);
    return _mm256_blend_epi32(O::first(v, s), O::last(v, s), 0xf0);
}
// Sort a vector whose lanes rise and then fall, or the other way round.
template<class O>
[[gnu::always_inline]] inline reg finish_lanes(reg v) noexcept {
    v = exchange_halves<O, false>(v);
    if constexpr (O::lanes == 8) v = exchange_lanes<O, 2>(v);
    return exchange_lanes<O, 1>(v);
}
template<class O>
[[gnu::always_inline]] inline reg sort_lanes(reg v) noexcept {
    v = exchange_lanes<O, 1>(v);
    if constexpr (O::lanes == 8) {
        v = exchange_lanes<O, 3>(v);
        v = exchange_lanes<O, 1>(v);
    }
    v = exchange_halves<O, true>(v);
    if constexpr (O::lanes == 8) v = exchange_lanes<O, 2>(v);
    return exchange_lanes<O, 1>(v);
}

// Merge two sorted runs of K vectors each, one after the other.
template<class O, int K>
[[gnu::always_inline]] inline void merge_runs(reg* v) noexcept {
    using T = typename O::key;
#pragma GCC unroll 8
    for (int i = 0; i < K; ++i) {
        reg other = reversed<T>(v[2 * K - 1 - i]);
        O::exchange(v[i], other);
        v[2 * K - 1 - i] = other;
    }
    // The upper half is now reversed as a whole, which its own steps don't mind.
#pragma GCC unroll 4
    for (int half = K / 2; half > 0; half /= 2)
#pragma GCC unroll 8
        for (int i = 0; i < 2 * K; i += 2 * half)
#pragma GCC unroll 8
            for (int j = i; j < i + half; ++j) O::exchange(v[j], v[j + half]);
#pragma GCC unroll 8
    for (int i = 0; i < 2 * K; ++i) v[i] = finish_lanes<O>(v[i]);
}

// Turn sorted columns into sorted rows.
template<class T>
[[gnu::always_inline]] inline void transpose(reg* v) noexcept {
    if constexpr (sizeof(T) == 8) {
        const reg a = _mm256_unpacklo_epi64(v[0], v[1]), b = _mm256_unpackhi_epi64(v[0], v[1]);
        const reg c = _mm256_unpacklo_epi64(v[2], v[3]), d = _mm256_unpackhi_epi64(v[2], v[3]);
        v[0] = _mm256_permute2x128_si256(a, c, 0x20);
        v[1] = _mm256_permute2x128_si256(b, d, 0x20);
        v[2] = _mm256_permute2x128_si256(a, c, 0x31);
        v[3] = _mm256_permute2x128_si256(b, d, 0x31);
    } else {
        reg a[8], b[8];
#pragma GCC unroll 4
        for (int i = 0; i < 4; ++i) {
            a[2 * i] = _mm256_unpacklo_epi32(v[2 * i], v[2 * i + 1]);
            a[2 * i + 1] = _mm256_unpackhi_epi32(v[2 * i], v[2 * i + 1]);
        }
#pragma GCC unroll 2
        for (int i = 0; i < 8; i += 4) {
            b[i] = _mm256_unpacklo_epi64(a[i], a[i + 2]);
            b[i + 1] = _mm256_unpackhi_epi64(a[i], a[i + 2]);
            b[i + 2] = _mm256_unpacklo_epi64(a[i + 1], a[i + 3]);
            b[i + 3] = _mm256_unpackhi_epi64(a[i + 1], a[i + 3]);
        }
#pragma GCC unroll 4
        for (int i = 0; i < 4; ++i) {
            v[i] = _mm256_permute2x128_si256(b[i], b[i + 4], 0x20);
            v[i + 4] = _mm256_permute2x128_si256(b[i], b[i + 4], 0x31);
        }
    }
}
template<class O>
[[gnu::always_inline]] inline void sort_columns4(reg* v) noexcept {
    O::exchange(v[0], v[2]); O::exchange(v[1], v[3]);
    O::exchange(v[0], v[1]); O::exchange(v[2], v[3]);
    O::exchange(v[1], v[2]);
}
// The network of 19 comparators in 6 layers.
template<class O>
[[gnu::always_inline]] inline void sort_columns8(reg* v) noexcept {
    O::exchange(v[0], v[2]); O::exchange(v[1], v[3]); O::exchange(v[4], v[6]); O::exchange(v[5], v[7]);
    O::exchange(v[0], v[4]); O::exchange(v[1], v[5]); O::exchange(v[2], v[6]); O::exchange(v[3], v[7]);
    O::exchange(v[0], v[1]); O::exchange(v[2], v[3]); O::exchange(v[4], v[5]); O::exchange(v[6], v[7]);
    O::exchange(v[2], v[4]); O::exchange(v[3], v[5]);
    O::exchange(v[1], v[4]); O::exchange(v[3], v[6]);
    O::exchange(v[1], v[2]); O::exchange(v[3], v[4]); O::exchange(v[5], v[6]);
}

// Rows sorted vectors of keys, and nothing in memory after them.
template<class O, int Rows>
[[gnu::noinline]] void sort_rows(typename O::key* keys, std::size_t n) noexcept {
    using T = typename O::key;
    constexpr std::size_t w = O::lanes;
    reg v[Rows];
    // The last vector may be partly filled. Its other lanes get keys that stay behind.
    const auto full = static_cast<int>(n / w);
#pragma GCC unroll 8
    for (int i = 0; i < Rows; ++i) {
        const int have = i < full ? static_cast<int>(w) : i == full ? static_cast<int>(n % w) : 0;
        if (have == static_cast<int>(w)) v[i] = load(keys + static_cast<std::size_t>(i) * w);
        else {
            v[i] = splat(O::last_value());
            if (have) {
                const reg mine = load(first_lanes + 8 - have * static_cast<int>(sizeof(T) / 4));
                v[i] = choose(v[i], load_first(keys + static_cast<std::size_t>(i) * w, have), mine);
            }
        }
    }
    if constexpr (Rows == 8 && w == 8) {
        sort_columns8<O>(v);
        transpose<T>(v);
    } else if constexpr (Rows >= 4 && w == 4) {
#pragma GCC unroll 2
        for (int i = 0; i < Rows; i += 4) {
            sort_columns4<O>(v + i);
            transpose<T>(v + i);
        }
    } else {
#pragma GCC unroll 4
        for (int i = 0; i < Rows; ++i) v[i] = sort_lanes<O>(v[i]);
    }
    if constexpr (Rows >= 2)
#pragma GCC unroll 4
        for (int i = 0; i < Rows; i += 2) merge_runs<O, 1>(v + i);
    if constexpr (Rows >= 4)
#pragma GCC unroll 2
        for (int i = 0; i < Rows; i += 4) merge_runs<O, 2>(v + i);
    if constexpr (Rows >= 8) merge_runs<O, 4>(v);
    if constexpr (std::is_floating_point_v<T>) {
        // A NaN can leave some of the added keys in front of the caller's. Then the order means
        // nothing anyway, and storing it would replace values.
        const std::uint32_t all = (1u << w) - 1;
        std::uint32_t behind = all;
#pragma GCC unroll 8
        for (int i = 0; i < Rows; ++i)
            if (i >= full) behind &= lanes_of<T>(equal<T>(v[i], splat(O::last_value()))) | (i == full ? (1u << n % w) - 1 : 0);
        if (behind != all) [[unlikely]] return;
    }
#pragma GCC unroll 8
    for (int i = 0; i < Rows; ++i) {
        if (i < full) store(keys + static_cast<std::size_t>(i) * w, v[i]);
        else if (i == full && n % w) {
            alignas(32) T last[w];
            store(last, v[i]);
            for (std::size_t j = 0; j < n % w; ++j) keys[static_cast<std::size_t>(i) * w + j] = last[j];
        }
    }
}

template<class O>
void sort_base(typename O::key* keys, std::size_t n) noexcept {
    using T = typename O::key;
    constexpr std::size_t w = O::lanes;
    if (n <= 3) {
        // Too few for vectors.
        const auto exchange = [&](int i, int j) {
            const T a = keys[i], b = keys[j];
            const bool swap = O::before(b, a);
            keys[i] = swap ? b : a;
            keys[j] = swap ? a : b;
        };
        if (n < 2) return;
        if (n == 3) {
            exchange(1, 2);
            exchange(0, 2);
        }
        exchange(0, 1);
    } else if (n <= w) sort_rows<O, 1>(keys, n);
    else if (n <= 2 * w) sort_rows<O, 2>(keys, n);
    else if (n <= 4 * w) sort_rows<O, 4>(keys, n);
    else sort_rows<O, 8>(keys, n);
}

// ---- Quicksort ----

struct random_places {
    std::uint64_t state = 0x9e3779b97f4a7c15;
    std::size_t operator()(std::size_t below) noexcept {
        state ^= state << 13;
        state ^= state >> 7;
        state ^= state << 17;
        return static_cast<std::size_t>((state & 0xffffffff) * std::min<std::uint64_t>(below, 0xffffffff) >> 32);
    }
};

// The median of a sample of 2 to 8 vectors from random places.
template<class O>
typename O::key choose_pivot(const typename O::key* keys, std::size_t n, random_places& random) noexcept {
    using T = typename O::key;
    constexpr std::size_t w = O::lanes;
    const std::size_t rows = n < 512 ? 2 : n < 8192 ? 4 : 8;
    T sample[8 * w];
    for (std::size_t i = 0; i < rows; ++i) store(sample + i * w, load(keys + random(n - w + 1)));
    sort_base<O>(sample, rows * w);
    return sample[rows * w / 2];
}

// Whether all keys are the same. Otherwise first is the first of them in the order.
template<class O>
bool all_same(const typename O::key* keys, std::size_t n, typename O::key& first) noexcept {
    const std::size_t i = extreme_index<O::before(1, 0)>(keys, n), j = extreme_index<!O::before(1, 0)>(keys, n);
    first = keys[i];
    return !O::before(keys[i], keys[j]);
}

template<class O>
void quicksort(typename O::key* keys, std::size_t n, int depth, random_places& random) {
    using T = typename O::key;
    while (n > base_size<T>) {
        if (depth-- <= 0) return std::sort(keys, keys + n, typename O::by{}); // Never quadratic.
        const T pivot = choose_pivot<O>(keys, n, random);
        std::size_t front = partition(keys, n, after_pivot<O>(pivot));
        if (front == n) {
            // The pivot was the last key, perhaps the only one. The first splits off.
            T first;
            if (all_same<O>(keys, n, first)) return;
            front = partition(keys, n, after_pivot<O>(first));
            keys += front;
            n -= front;
            continue;
        }
        quicksort<O>(keys, front, depth, random);
        keys += front;
        n -= front;
    }
    sort_base<O>(keys, n);
}

template<class O>
struct key_lanes {
    using T = typename O::key;
    static reg load(const T* p) noexcept { return narrow::load(p); }
    static void store(T* p, reg v) noexcept { narrow::store(p, v); }
    static std::uint32_t after(reg v, T x) noexcept { return after_pivot<O>(x)(nullptr, v); }
    // Of the keys at p, those that belong before the one ahead of them.
    static std::uint32_t falls(const T* p) noexcept {
        const reg x = comparable<T>(narrow::load(p)), ahead = comparable<T>(narrow::load(p - 1));
        return lanes_of<T>(O::before(T{1}, T{0}) ? below<T>(ahead, x) : below<T>(x, ahead));
    }
};
template<class O>
void vector_sort(typename O::key* keys, std::size_t n);
// For keys that are mostly in order. Returns whether they are sorted now.
template<class O>
bool sort_nearly(typename O::key* keys, std::size_t n) {
    using mender = detail::mender<O, key_lanes<O>>;
    return mender::mostly_rise(keys, n) && mender::mend(keys, n, vector_sort<O>);
}

template<class O>
[[gnu::noinline]] void sort_long(typename O::key* keys, std::size_t n) {
    constexpr bool down = O::before(1, 0);
    // Sorted already, or the other way round? Random keys show at once that they are not.
    const std::size_t rises = first_descent<down>(keys, n - 1);
    if (rises == n - 1) return;
    if (rises < 2 && first_descent<!down>(keys, n - 1) == n - 1) return std::reverse(keys, keys + n);
    if (sort_nearly<O>(keys, n)) return;
    random_places random;
    quicksort<O>(keys, n, 2 * static_cast<int>(std::bit_width(n)) + 4, random);
}
template<class O>
void sort_short(typename O::key* keys, std::size_t n) {
    // Random keys are hardly ever sorted, so this guess is a good one.
    if (n > O::lanes && first_descent<O::before(1, 0)>(keys, n - 1) == n - 1) return;
    sort_base<O>(keys, n);
}
template<class O>
void vector_sort(typename O::key* keys, std::size_t n) {
    if (n <= base_size<typename O::key>) sort_short<O>(keys, n);
    else sort_long<O>(keys, n);
}

// For keys that are mostly in order: the key at nth is close to the right one, and few keys
// are on the wrong side of it. Finding those takes no stores, and only they move. A look at
// some places tells whether they are few. Returns whether nth is in its place, and else what
// is left to do in keys, n and nth.
template<class O>
[[gnu::noinline]] bool select_nearly(typename O::key*& keys, std::size_t& n, std::size_t& nth) {
    using T = typename O::key;
    constexpr std::size_t w = width<T>;
    std::size_t moves = 8 + n / 16;
    for (int round = 0; round < 6; ++round) {
        // It may be one that is out of place, so take the middle one of three.
        if (nth && nth + 1 < n) {
            T &a = keys[nth - 1], &x = keys[nth], &c = keys[nth + 1];
            if (O::before(x, a)) std::swap(a, x);
            if (O::before(c, x)) std::swap(c, x);
            if (O::before(x, a)) std::swap(a, x);
        }
        const T pivot = keys[nth];
        const auto is_late = after_pivot<O>(pivot);
        if (!round) {
            constexpr std::size_t looks = 4;
            const std::size_t behind = n - nth - 1;
            std::size_t seen = 0, wrong = 0;
            for (std::size_t i = 0; i < looks; ++i) {
                if (nth >= w) seen += w, wrong += static_cast<std::size_t>(std::popcount(is_late(nullptr, load(keys + (nth - w) * i / (looks - 1)))));
                if (behind >= w) seen += w, wrong += static_cast<std::size_t>(std::popcount(is_late.ahead(load(keys + nth + 1 + (behind - w) * i / (looks - 1)))));
            }
            if (wrong >= seen - seen / 8) {
                std::reverse(keys, keys + n);
                continue;
            }
            if (wrong > seen / 8) return false;
        }
        // The next key from i on that belongs behind the pivot, and the last one before j that belongs ahead of it.
        const auto late = [&](std::size_t i) {
            for (; nth - i >= w; i += w)
                if (const auto m = is_late(nullptr, load(keys + i))) return i + static_cast<std::size_t>(std::countr_zero(m));
            while (i < nth && !O::before(pivot, keys[i])) ++i;
            return i;
        };
        const auto early = [&](std::size_t j) {
            for (; j - nth > w; j -= w)
                if (const auto m = is_late.ahead(load(keys + j - w))) return j - w + static_cast<std::size_t>(std::bit_width(m));
            while (j > nth + 1 && !O::before(keys[j - 1], pivot)) --j;
            return j;
        };
        std::size_t i = late(0), j = early(n);
        for (; i < nth && j > nth + 1; i = late(i + 1), j = early(j - 1)) {
            if (!moves--) return false;
            std::swap(keys[i], keys[j - 1]);
        }
        if (i == nth && j == nth + 1) return true;
        // One side has some left. They go next to the pivot, and it moves to their other end.
        std::size_t edge = nth;
        if (i < nth) {
            for (; i < edge; i = late(i + 1)) {
                if (!moves--) return false;
                while (i < edge && O::before(pivot, keys[edge - 1])) --edge;
                if (i < edge) std::swap(keys[i], keys[--edge]);
            }
            std::swap(keys[edge], keys[nth]);
            keys += edge + 1;
            n -= edge + 1;
            nth -= edge + 1;
        } else {
            for (; j > edge + 1; j = early(j - 1)) {
                if (!moves--) return false;
                while (j > edge + 1 && O::before(keys[edge + 1], pivot)) ++edge;
                if (j > edge + 1) std::swap(keys[j - 1], keys[++edge]);
            }
            std::swap(keys[edge], keys[nth]);
            n = edge;
        }
    }
    return false;
}

template<class O>
void select_nth(typename O::key* keys, std::size_t n, std::size_t nth) {
    using T = typename O::key;
    if (n < 6 * width<T>) return sort_short<O>(keys, n);
    if (select_nearly<O>(keys, n, nth)) return;
    random_places random;
    int depth = 2 * static_cast<int>(std::bit_width(n)) + 4;
    while (n > base_size<T>) {
        if (depth-- <= 0) return std::nth_element(keys, keys + nth, keys + n, typename O::by{});
        T pivot = choose_pivot<O>(keys, n, random);
        std::size_t front = partition(keys, n, after_pivot<O>(pivot));
        if (front == n) {
            if (all_same<O>(keys, n, pivot)) return;
            front = partition(keys, n, after_pivot<O>(pivot));
            if (nth < front) return;
        }
        if (nth < front) n = front;
        else {
            keys += front;
            n -= front;
            nth -= front;
        }
    }
    sort_base<O>(keys, n);
}

template<class I, class T = std::iter_value_t<I>>
concept sortable = std::contiguous_iterator<I> && std::same_as<std::iter_reference_t<I>, T&> && !std::is_volatile_v<T> &&
    ((std::integral<T> && !std::same_as<T, bool> && (sizeof(T) == 4 || sizeof(T) == 8)) || std::same_as<T, float> || std::same_as<T, double>);

} // namespace vibes::detail::narrow
#undef VIBES_LAMBDA_INLINE
#endif // VIBES_NARROW == 32
