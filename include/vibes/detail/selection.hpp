#pragma once

#include "../sort.hpp"
#include "predicate.hpp"
#include "search.hpp"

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

// Fewer than 8, without a branch on the answers.
template<class I, class P>
I partition_few(I first, I last, P& pred) {
    const auto n = last - first;
    std::iter_difference_t<I> yes = 0;
    for (std::iter_difference_t<I> i = 0; i < n; ++i) {
        const bool keep = static_cast<bool>(pred(first[i]));
        const auto x = first[i];
        first[i] = first[yes];
        first[yes] = x;
        yes += keep;
    }
    return first + yes;
}

// The same in order.
template<class I, class P>
I stable_partition_few(I first, I last, P& pred) {
    std::iter_value_t<I> rejected[8];
    I yes = first;
    std::size_t no = 0;
    for (; first != last; ++first) {
        const bool keep = static_cast<bool>(pred(*first));
        const auto x = *first;
        *yes = x;
        rejected[no] = x;
        yes += keep;
        no += !keep;
    }
    for (std::size_t i = 0; i < no; ++i) yes[static_cast<std::iter_difference_t<I>>(i)] = rejected[i];
    return yes;
}

template<class I, class P>
VIBES_SORT_APART std::size_t partition_far(I first, std::size_t n, P pred) {
    return partition_blocks(first, n, pred);
}

template<class P, class T>
VIBES_SORT_APART std::size_t partition_around(T* p, std::size_t n, T value) {
    alignas(64) T buffer[sorting::buffer_size<T>];
    return sorting::partition<split_order<T, P>>(p, n, value, buffer);
}

template<class I, class P>
VIBES_SORT_APART I stable_partition_far(I first, I last, P pred) {
    using T = std::iter_value_t<I>;
    const auto n = static_cast<std::size_t>(last - first);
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
} // namespace vibes::detail

namespace vibes {

template<class I, class P>
constexpr I partition(I first, I last, P pred) {
#if VIBES_AVX512
    using T = std::iter_value_t<I>;
    if constexpr (detail::block_predicate<I, P> && sizeof(T) >= 4) // On bytes the host is faster.
        if (!std::is_constant_evaluated() && last - first < 8) return detail::partition_few(first, last, pred);
    if constexpr (detail::bound_comparison<I, P> && sizeof(T) >= 2 && detail::can_compress<T>) {
        if (!std::is_constant_evaluated() && last - first >
            static_cast<std::iter_difference_t<I>>(detail::sorting::base_size<T>)) {
            return first + detail::partition_around<P>(std::to_address(first), last - first, pred.value);
        }
    } else if constexpr (detail::block_predicate<I, P> && detail::can_compress<T>) {
        if (detail::use_lanes(first, last)) {
            const auto n = static_cast<std::size_t>(last - first);
            return first + (n <= 2 * detail::width<T> ? detail::partition_short(first, n, std::move(pred)) : detail::partition_far(first, n, std::move(pred)));
        }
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
        if (last - first < 8) return detail::stable_partition_few(first, last, pred);
        const auto n = static_cast<std::size_t>(last - first);
        return n <= 2 * detail::width<T> ? first + detail::partition_short(first, n, std::move(pred)) : detail::stable_partition_far(first, last, std::move(pred));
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
void stable_sort(I first, I last, C comp = {}) {
#if VIBES_AVX512
    // Equal numbers cannot be told apart, except for zeros of either sign.
    // Keep the host algorithm for those, for records and for custom orders.
    if constexpr (detail::sorting::vector_sortable<I, C>) {
        if constexpr (std::floating_point<std::iter_value_t<I>>) {
            if (detail::use_blocks(first, last) && !detail::mixed_zeros(std::to_address(first), last - first))
                return vibes::sort(first, last, comp);
        } else {
            return vibes::sort(first, last, comp);
        }
    }
#endif
    std::stable_sort(first, last, comp);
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
