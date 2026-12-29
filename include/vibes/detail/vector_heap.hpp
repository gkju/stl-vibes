#pragma once

#include "sort_base.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>

// Heapsort on a binary heap whose nodes are whole vectors. Every node is sorted,
// and no key of a child belongs after a key of its parent. The root then holds the
// last keys of the heap in order, so one trip down the heap places a full vector.
// The idea is that of the parallel heap by Deo and Prasad (1992). It sorts in
// place, in O(n log n) steps for every input.

#if VIBES_SORT_AVX512
namespace vibes::detail::sorting {

// Two sorted vectors become one sorted sequence, a before b.
template<class O>
VIBES_SORT_INLINE void merge_sorted(__m512i& a, __m512i& b) {
    constexpr auto w = O::lanes;
    auto high = swap_lanes<typename O::key, w - 1>(b);
    O::exchange(a, high);
    a = merge_lanes<O, w / 2>(a);
    b = merge_lanes<O, w / 2>(high);
}

template<class O>
struct vector_heap {
    using T = typename O::key;
    static constexpr auto w = O::lanes;
    T* keys; // on a cache line

    __m512i load(std::size_t node) const { return _mm512_load_si512(keys + node * w); }
    void store(std::size_t node, __m512i v) const { _mm512_store_si512(keys + node * w, v); }

    // Give the empty node 'hole' and the sorted keys x their places in the subtree
    // at 'hole'. The heap has 'size' nodes.
    void place(std::size_t hole, __m512i x, std::size_t size) const {
        const auto top = hole;
        // Fill the hole with the last keys of its two children. The rest goes to the
        // child with the earlier first key, because everything below that child comes
        // before this key. The other child is the new hole. Choosing it takes two
        // scalar loads, so the merges of all levels overlap in the pipeline.
        std::size_t child;
        while ((child = 2 * hole + 1) + 1 < size) {
            const std::size_t left_is_first = O::before(keys[child * w], keys[(child + 1) * w]);
            // Only a heap larger than the level 2 cache has nodes this far down.
            if (hole >= 4096 && 4 * hole + 6 < size)
                for (std::size_t i = 3; i <= 6; ++i) _mm_prefetch(reinterpret_cast<const char*>(keys + (4 * hole + i) * w), _MM_HINT_T0);
            auto low = load(child), high = load(child + 1);
            merge_sorted<O>(low, high);
            store(hole, high);
            hole = child + left_is_first;
            store(child + 1 - left_is_first, low);
        }
        if (child < size) {
            store(hole, load(child));
            hole = child;
        }
        // The path from here up to 'top' is sorted. Move x up to its place in it.
        while (hole > top) {
            const auto parent = (hole - 1) / 2;
            auto low = load(parent), high = swap_lanes<T, w - 1>(x);
            if (!(O::after(high, low) & 1)) break;
            O::exchange(low, high);
            store(hole, merge_lanes<O, w / 2>(low));
            x = merge_lanes<O, w / 2>(high);
            hole = parent;
        }
        store(hole, x);
    }
};

// Needs n > base_size.
template<class O>
void heap_sort(typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    constexpr auto w = O::lanes;
    // The heap covers the whole cache lines. The keys around it have to end up as
    // the first and the last ones.
    const auto ahead = (64 - reinterpret_cast<std::uintptr_t>(keys) % 64) % 64 / sizeof(T);
    const auto behind = (n - ahead) % w;
    const auto nodes = (n - ahead) / w;
    const vector_heap<O> heap{keys + ahead};

    if constexpr (std::is_floating_point_v<T>) {
        // Padding could take the place of keys, see has_nan().
        for (std::size_t i = 0; i < n; i += w) {
            const __m512i v[] = {_mm512_loadu_si512(keys + std::min(i, n - w))};
            if (has_nan<T>(v)) return;
        }
    }
    alignas(64) T ends[2 * w];
    std::fill(ends, ends + w, order<T, std::same_as<O, order<T, false>>>::last_value());
    std::fill(ends + w, ends + 2 * w, O::last_value());
    std::copy(keys, keys + ahead, ends + w - ahead);
    std::copy(keys + n - behind, keys + n, ends + w);
    sort_base<O>(ends, w);
    sort_base<O>(ends + w, w);
    auto front = _mm512_load_si512(ends), back = _mm512_load_si512(ends + w);
    merge_sorted<O>(front, back);
    _mm512_store_si512(ends, front);
    _mm512_store_si512(ends + w, back);

    // Sort blocks that fit into registers and trade their keys with the two ends.
    // Random keys soon leave both ends as they are. A key that one end gives away
    // never belongs to the other end, since 'front' stays before 'back'.
    constexpr auto block = base_size<T> / w;
    for (std::size_t i = 0; i < nodes; i += block) {
        const auto count = std::min(block, nodes - i);
        sort_base<O>(heap.keys + i * w, count * w);
        if (ahead) {
            for (auto k = i; k < i + count && O::before(heap.keys[k * w], ends[w - 1]); ++k) {
                auto v = heap.load(k);
                merge_sorted<O>(front, v);
                heap.store(k, v);
                _mm512_store_si512(ends, front);
            }
        }
        if (behind) {
            for (auto k = i + count; k > i && O::before(ends[w], heap.keys[k * w - 1]); --k) {
                auto v = heap.load(k - 1);
                merge_sorted<O>(v, back);
                heap.store(k - 1, v);
                _mm512_store_si512(ends + w, back);
            }
        }
    }
    std::copy(ends + w - ahead, ends + w, keys);
    std::copy(ends + w, ends + w + behind, keys + n - behind);

    for (auto i = nodes / 2; i-- > 0;) heap.place(i, heap.load(i), nodes);
    for (auto last = nodes - 1; last > 0; --last) {
        const auto x = heap.load(last);
        heap.store(last, heap.load(0));
        heap.place(0, x, last);
    }
}

// For the last parameter of quicksort, to compare it with the default.
struct vector_heapsort {
    template<class O>
    static void sort(typename O::key* keys, std::size_t n) { heap_sort<O>(keys, n); }
};

} // namespace vibes::detail::sorting
#endif // VIBES_SORT_AVX512
