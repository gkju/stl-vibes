#pragma once

#include "../sort.hpp"
#include "predicate.hpp"
#include "search.hpp"

#include <cstdint>
#include <functional>
#include <memory>
#include <new>
#include <utility>

namespace vibes::detail {

#if VIBES_AVX512
// Sorting's two-ended partitioner accepts a mask for the right side.
template<class T, class P>
struct split_order {
    using key = T;
    static constexpr auto lanes = width<T>;
    static bits after(__m512i v, __m512i pivot) {
        const auto yes = std::same_as<P, equal_to<T>> ? matches<T>(v, pivot) : below<T>(v, pivot);
        return active(lanes) ^ yes;
    }
};

// Retain just the part containing nth. Cap work spent on bad pivots,
// then let the host selection algorithm finish the remaining interval.
template<class Order>
void select_nth(typename Order::key* a, std::size_t n, std::size_t nth) {
    using T = typename Order::key;
    alignas(64) T buffer[sorting::buffer_size<T>];
    sorting::random_bits random;
    auto budget = 4 * std::min(n, std::numeric_limits<std::size_t>::max() / 4);
    while (n > sorting::base_size<T> && n <= budget) {
        budget -= n;
        const auto pivot = sorting::choose_pivot<Order>(a, n, random);
        auto k = sorting::partition<Order>(a, n, pivot, buffer);
        if (k == n) {
            const auto [low, high] = sorting::scan_bounds<Order>(a, n);
            if (!Order::before(low, high)) return;
            k = sorting::partition<Order>(a, n, low, buffer);
            if (nth < k) return;
        }
        if (nth < k) n = k;
        else {
            a += k;
            n -= k;
            nth -= k;
        }
    }
    std::nth_element(a, a + nth, a + n, Order::before);
}

// Whether zeros of both signs occur. They compare equal but look different.
template<class T>
bool mixed_zeros(const T* p, std::size_t n) {
    const auto zero = _mm512_setzero_si512(), minus = broadcast(-T{0});
    using U = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
    bits positive = 0, negative = 0;
    std::size_t i = 0;
    for (; n - i >= width<T>; i += width<T>) {
        const auto v = _mm512_loadu_si512(p + i);
        positive |= matches<U>(v, zero);
        negative |= matches<U>(v, minus);
    }
    for (; i < n; ++i) {
        const auto x = std::bit_cast<U>(p[i]);
        positive |= x == 0;
        negative |= x == std::bit_cast<U>(-T{0});
    }
    return positive && negative;
}

template<bool Down, class T>
std::size_t heap_prefix(const T* p, std::size_t n) {
    // Children 1 and 2 have parent 0, children 3 and 4 have parent 1, etc.
    constexpr auto w = width<T>;
    alignas(64) static constexpr auto indices = [] {
        std::array<std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>, width<T>> v{};
        for (std::size_t j = 0; j < v.size(); ++j) v[j] = j / 2;
        return v;
    }();
    const auto index = _mm512_load_si512(indices.data());
    std::size_t i = 1;
    for (; n - i >= w; i += w) {
        const auto v = _mm512_loadu_si512(p + (i - 1) / 2);
        const auto parents = sizeof(T) == 4 ? _mm512_permutexvar_epi32(index, v)
                                             : _mm512_permutexvar_epi64(index, v);
        const auto kids = _mm512_loadu_si512(p + i);
        const auto bad = Down ? below<T>(kids, parents) : below<T>(parents, kids);
        if (bad) return i + std::countr_zero(bad);
    }
    for (; i < n; ++i) {
        const auto parent = p[(i - 1) / 2];
        if (Down ? p[i] < parent : parent < p[i]) break;
    }
    return i;
}

// Vector code wants an aligned frame and saved registers. In a function of its own
// it leaves short ranges, which go to the host, without that cost.
template<class I, class P>
VIBES_SORT_APART std::size_t partition_any(I first, std::size_t n, P pred) {
    return n <= 2 * width<std::iter_value_t<I>> ? partition_short(first, n, pred) : partition_blocks(first, n, pred);
}

template<class P, class T>
VIBES_SORT_APART std::size_t partition_around(T* p, std::size_t n, T value) {
    alignas(64) T buffer[sorting::buffer_size<T>];
    return sorting::partition<split_order<T, P>>(p, n, value, buffer);
}

template<class I, class P>
VIBES_SORT_APART I stable_partition_any(I first, I last, P pred) {
    using T = std::iter_value_t<I>;
    const auto n = static_cast<std::size_t>(last - first);
    if (n <= 2 * width<T>) return first + partition_short(first, n, pred);
    std::unique_ptr<T[]> rejected(new (std::nothrow) T[n]);
    if (!rejected) return std::stable_partition(first, last, pred);
    T* p = std::to_address(first);
    // The accepted stream never overwrites a future input.
    std::size_t k;
    if constexpr (bound_comparison<I, P>) k = split_copy(p, n, p, rejected.get(), pred);
    else k = split_blocks(first, n, p, rejected.get(), pred);
    std::copy_n(rejected.get(), n - k, p + k);
    return first + k;
}
#endif

// Merge the indices into dst. Each half finishes in src.
template<class T, class C>
void stable_positions(T* a, C& comp, std::uint32_t* src, std::uint32_t* dst,
                      std::size_t first, std::size_t last) {
    const auto less = [&](std::uint32_t i, std::uint32_t j) -> bool { return std::invoke(comp, a[i], a[j]); };
    if (last - first <= 8) {
        for (auto i = first; i < last; ++i) {
            const auto v = static_cast<std::uint32_t>(i);
            auto j = i;
            while (j > first && less(v, dst[j - 1])) {
                dst[j] = dst[j - 1];
                --j;
            }
            dst[j] = v;
        }
        return;
    }
    const auto middle = first + (last - first) / 2;
    detail::stable_positions(a, comp, dst, src, first, middle);
    detail::stable_positions(a, comp, dst, src, middle, last);
    auto i = first, j = middle;
    auto* out = dst + first;
    if (less(src[j], src[j - 1])) {
        while (i < middle && j < last) {
#if defined(__GNUC__) || defined(__clang__)
            // The index streams are sequential but the records can be far apart.
            constexpr std::size_t ahead = 8;
            if (i + ahead < middle) __builtin_prefetch(a + src[i + ahead]);
            if (j + ahead < last) __builtin_prefetch(a + src[j + ahead]);
#endif
            if (less(src[j], src[i])) *out++ = src[j++];
            else *out++ = src[i++];
        }
    }
    out = std::copy(src + i, src + middle, out);
    std::copy(src + j, src + last, out);
}

// Sort 32-bit positions, then move the records along permutation cycles.
template<class T, class C>
VIBES_SORT_APART bool stable_records(T* a, std::size_t n, C& comp) {
    using index = std::uint32_t;
    if (n > UINT32_MAX || n > PTRDIFF_MAX / (2 * sizeof(index))) return false;
    if (std::is_sorted(a, a + n, std::ref(comp))) return true;
    index local[64];
    std::unique_ptr<index[]> heap;
    auto* src = local;
    if (2 * n > std::size(local)) {
        heap.reset(new (std::nothrow) index[2 * n]);
        if (!heap) return false;
        src = heap.get();
    }
    detail::stable_positions(a, comp, src + n, src, 0, n);

    // A fixed point marks a record already visited on a permutation cycle.
    for (std::size_t i = 0; i < n; ++i) {
        if (src[i] == i) continue;
        T saved(std::move(a[i]));
        auto j = static_cast<index>(i);
        while (src[j] != i) {
            const index from = std::exchange(src[j], j);
            a[j] = std::move(a[from]);
            j = from;
        }
        a[j] = std::move(saved);
        src[j] = j;
    }
    return true;
}
} // namespace vibes::detail

namespace vibes {

template<class I, class P>
constexpr I partition(I first, I last, P pred) {
#if VIBES_AVX512
    using T = std::iter_value_t<I>;
    if constexpr (detail::bound_comparison<I, P> && sizeof(T) >= 2 && detail::can_compress<T>) {
        if (!std::is_constant_evaluated() && last - first >
            static_cast<std::iter_difference_t<I>>(detail::sorting::base_size<T>)) {
            return first + detail::partition_around<P>(std::to_address(first), last - first, pred.value);
        }
    } else if constexpr (detail::block_predicate<I, P> && detail::can_compress<T>) {
        if (detail::use_lanes(first, last))
            return first + detail::partition_any(first, static_cast<std::size_t>(last - first), std::move(pred));
    }
#elif VIBES_NARROW == 32
    using T = std::iter_value_t<I>;
    if constexpr (detail::block_predicate<I, P> && detail::can_compress<T>) {
        if (detail::use_lanes(first, last, detail::filter_start<T, detail::filter::partition>)) {
            const auto n = static_cast<std::size_t>(last - first);
            T* p = std::to_address(first);
            constexpr auto all = (1u << detail::narrow::width<T>) - 1;
            if constexpr (detail::bound_comparison<I, P>) {
                const detail::lane_test<T, P> test(pred);
                return first + static_cast<std::iter_difference_t<I>>(detail::narrow::partition(p, n, [&]<class... V>(const T* x, V... v) {
                    if constexpr (sizeof...(v)) return (detail::narrow::lanes_of<T>(test(v)), ...) ^ all;
                    else return !pred(*x);
                }));
            } else {
                return first + static_cast<std::iter_difference_t<I>>(detail::narrow::partition(p, n, [&]<class... V>(const T* x, V...) {
                    const auto at = first + static_cast<std::iter_difference_t<I>>(x - p);
                    if constexpr (sizeof...(V)) return detail::block_mask(at, pred) ^ all;
                    else return !static_cast<bool>(pred(*at));
                }));
            }
        }
    }
#endif
    return std::partition(first, last, pred);
}

template<class I, class P>
I stable_partition(I first, I last, P pred) {
#if VIBES_AVX512
    using T = std::iter_value_t<I>;
    if constexpr (detail::block_predicate<I, P> && detail::can_compress<T>) {
        if (detail::use_lanes(first, last)) return detail::stable_partition_any(first, last, std::move(pred));
    }
#endif
    return std::stable_partition(first, last, pred);
}

template<class I, class C = std::less<>>
constexpr void nth_element(I first, I nth, I last, C comp = {}) {
    if (nth == last) return;
#if VIBES_AVX512
    using T = std::iter_value_t<I>;
    if constexpr (detail::sorting::vector_sortable<I, C>) {
        if (!std::is_constant_evaluated() && last - first >
            static_cast<std::iter_difference_t<I>>(detail::sorting::base_size<T>)) {
            using order = detail::sorting::order<T, detail::sorting::sorts_down<C, T>>;
            return detail::select_nth<order>(std::to_address(first), last - first, nth - first);
        }
    }
#elif VIBES_NARROW == 32
    using T = std::iter_value_t<I>;
    if constexpr (detail::narrow::sortable<I> && (detail::sorting::sorts_up<C, T> || detail::sorting::sorts_down<C, T>)) {
        if (!std::is_constant_evaluated() && last - first > 1)
            return detail::narrow::select_nth<detail::narrow::order<T, detail::sorting::sorts_down<C, T>>>(
                std::to_address(first), static_cast<std::size_t>(last - first), static_cast<std::size_t>(nth - first));
    }
#endif
    std::nth_element(first, nth, last, comp);
}

template<class I, class C = std::less<>>
constexpr void partial_sort(I first, I middle, I last, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::sorting::vector_sortable<I, C>) {
        if (detail::use_blocks(first, middle)) {
            vibes::nth_element(first, middle, last, comp);
            return vibes::sort(first, middle, comp);
        }
    }
#endif
    std::partial_sort(first, middle, last, comp);
}

template<class I, class O, class C = std::less<>>
constexpr O partial_sort_copy(I first, I last, O out, O end, C comp = {}) {
#if VIBES_AVX512
    if constexpr (detail::same_lanes<I, O> && detail::sorting::vector_sortable<O, C>) {
        // If all keys fit, the destination is already the full sort buffer.
        if (detail::use_blocks(first, last) && last - first <= end - out) {
            const auto stop = std::copy(first, last, out);
            vibes::sort(out, stop, comp);
            return stop;
        }
    }
#endif
    return std::partial_sort_copy(first, last, out, end, comp);
}

template<class I, class C = std::less<>>
void stable_sort(I first, I last, C comp) {
#if VIBES_AVX512
    // Equal numbers cannot be told apart, except for zeros of either sign.
    // Keep the host algorithm for those and for custom numeric orders.
    if constexpr (detail::sorting::vector_sortable<I, C>) {
        if constexpr (std::floating_point<std::iter_value_t<I>>) {
            if (detail::use_blocks(first, last) && !detail::mixed_zeros(std::to_address(first), last - first))
                return vibes::sort(first, last, comp);
        } else {
            return vibes::sort(first, last, comp);
        }
    }
#endif
    if constexpr (std::contiguous_iterator<I>) {
        using T = std::iter_value_t<I>;
        if constexpr (sizeof(T) >= 128 && !std::is_trivially_copyable_v<T> &&
                      std::same_as<std::iter_reference_t<I>, T&> &&
                      std::is_nothrow_move_constructible_v<T> && std::is_nothrow_move_assignable_v<T>) {
            if (first == last ||
                detail::stable_records(std::to_address(first), static_cast<std::size_t>(last - first), comp)) return;
        }
    }
    std::stable_sort(first, last, comp);
}

template<class I>
void stable_sort(I first, I last) {
    if constexpr (std::contiguous_iterator<I>) vibes::stable_sort(first, last, std::less<>{});
    else std::stable_sort(first, last);
}

template<class I, class C = std::less<>>
constexpr I is_heap_until(I first, I last, C comp = {}) {
#if VIBES_AVX512
    using T = std::iter_value_t<I>;
    if constexpr (detail::ordered_lanes<I, C> && sizeof(T) >= 4) {
        if (detail::use_blocks(first, last))
            return first + detail::heap_prefix<detail::sorting::sorts_down<C, T>>(std::to_address(first), last - first);
    }
#endif
    return std::is_heap_until(first, last, comp);
}

template<class I, class C = std::less<>>
constexpr bool is_heap(I first, I last, C comp = {}) {
    return vibes::is_heap_until(first, last, comp) == last;
}

} // namespace vibes
