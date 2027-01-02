#pragma once

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstring>

// Sorting keys that are in order except for some. One pass takes out the keys that
// break the order, and the rest stays sorted. Then those few are sorted and merged in
// again. The plan is that of drop-merge sort by Ernerfeldt (2017), without its heap
// memory: the keys taken out wait in the places that the others left.
//
// It gives up once too many had to go, and quicksort takes over. So other inputs lose
// at most one pass, and random ones only the look at some places.

namespace vibes::detail {

// Lanes has a vector of keys: load, store, and after(v, x), which has one bit for each
// lane of v that belongs strictly after the key x. O::before(a, b) is the order.
template<class O, class Lanes>
struct mender {
    using T = typename O::key;
    static constexpr std::size_t w = O::lanes, most = 4096 / sizeof(T);
    // Taking out more than one key in so many costs as much as sorting, which is faster with more lanes.
    static constexpr std::size_t share = w > 4 ? 16 : 8;

    // How many keys from p on are in order, at least 1 and at most n.
    static std::size_t run(const T* p, std::size_t n) {
        std::size_t i = 1;
        for (; n - i >= w; i += w)
            if (const auto m = Lanes::falls(p + i)) return i + static_cast<std::size_t>(std::countr_zero(m));
        while (i < n && !O::before(p[i], p[i - 1])) ++i;
        return i;
    }

    // Whether nearly all keys rise, by a look at some places. Keys that nearly all fall are
    // turned round first. Here keys rise if they follow O.
    static bool mostly_rise(T* keys, std::size_t n) {
        constexpr std::size_t looks = 8;
        const std::size_t last = n - 1 - w;
        std::size_t falls = 0;
        for (std::size_t i = 0; i < looks; ++i) falls += static_cast<std::size_t>(std::popcount(Lanes::falls(keys + 1 + last * i / (looks - 1))));
        constexpr std::size_t few = looks * w / share;
        if (falls >= looks * w - few) return std::reverse(keys, keys + n), true;
        return falls <= few;
    }

    // Merge the m sorted keys at 'from' into the n sorted ones at 'keys', which have room for them behind.
    static void merge(T* keys, std::size_t n, const T* from, std::size_t m) {
        for (; m; --m) {
            const T x = from[m - 1];
            while (n >= w) {
                const auto v = Lanes::load(keys + n - w);
                const auto count = static_cast<std::size_t>(std::popcount(Lanes::after(v, x)));
                if (count < w && m < w) break; // The others would land on keys that haven't moved.
                Lanes::store(keys + n - w + m, v);
                n -= count;
                if (count < w) break;
            }
            for (; n && O::before(x, keys[n - 1]); --n) keys[n - 1 + m] = keys[n - 1];
            keys[n + m - 1] = x;
        }
    }
    // The same for m sorted keys right behind the others.
    static void merge_behind(T* keys, std::size_t n, std::size_t m, T* spare) {
        while (n && m > most) {
            const std::size_t half = m / 2;
            const auto at = static_cast<std::size_t>(std::upper_bound(keys, keys + n, keys[n + half], O::before) - keys);
            std::rotate(keys + at, keys + n, keys + n + half);
            merge_behind(keys, at, half, spare);
            keys += at + half;
            n -= at;
            m -= half;
        }
        if (!n) return;
        std::memcpy(spare, keys + n, m * sizeof(T));
        merge(keys, n, spare, m);
    }

    // Returns whether the keys are sorted now. Otherwise they are all there in some order.
    // sort(keys, n) sorts the ones taken out.
    template<class Sort>
    [[gnu::noinline]] static bool mend(T* keys, std::size_t n, Sort sort) {
        T spare[most];
        // keys[0] to keys[kept - 1] are in order. The ones taken out are in 'spare' while
        // they fit, and then between 'kept' and 'i'.
        std::size_t kept = run(keys, n), i = kept, streak = 0;
        bool fits = true;
        while (i < n) {
            const T x = keys[i];
            if (O::before(x, keys[kept - 1])) {
                std::size_t gone = i - kept;
                // Either x came too late, or some before it came too early. Take out as many of
                // those as had to go since the last one that stayed, if that helps.
                std::size_t back = streak + 1;
                const bool early = kept > back && !O::before(x, keys[kept - 1 - back]);
                if (gone + back >= 8 + i / share) break;
                if (fits && gone + back > most) {
                    std::memcpy(keys + kept, spare, gone * sizeof(T));
                    fits = false;
                }
                if (!early) {
                    if (fits) spare[gone] = x;
                    ++i;
                    ++streak;
                    continue;
                }
                do {
                    --kept;
                    if (fits) spare[gone++] = keys[kept];
                } while (--back && O::before(x, keys[kept - 1]));
            }
            streak = 0;
            const std::size_t more = run(keys + i, std::min<std::size_t>(n - i, 1024));
            if (fits) {
                if (kept != i) std::memmove(keys + kept, keys + i, more * sizeof(T));
            } else std::swap_ranges(keys + i, keys + i + more, keys + kept);
            kept += more;
            i += more;
        }
        const std::size_t gone = i - kept;
        if (i < n) {
            if (fits) std::memcpy(keys + kept, spare, gone * sizeof(T));
            return false;
        }
        if (fits) {
            sort(spare, gone);
            merge(keys, kept, spare, gone);
        } else {
            sort(keys + kept, gone);
            merge_behind(keys, kept, gone, spare);
        }
        return true;
    }
};

} // namespace vibes::detail
