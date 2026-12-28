#pragma once

#include "detail/sequence.hpp"
#include "sort.hpp"

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>

namespace vibes {
namespace detail {

#if VIBES_AVX512
// Avoid forming a potentially out-of-range destination end for filtering operations.
template<class T>
bool aliases(const T& value, T* dest, std::size_t n) {
    const auto offset = reinterpret_cast<std::uintptr_t>(&value) -
                        reinterpret_cast<std::uintptr_t>(dest);
    return offset / sizeof(T) < n;
}

template<class T>
std::size_t last_equal(const T* p, std::size_t n, T value) {
    const auto needle = broadcast(value);
    std::size_t i = n;
    while (i >= width<T>) {
        i -= width<T>;
        const bits hits = matches<T>(_mm512_loadu_si512(p + i), needle);
        if (hits) return i + 63 - std::countl_zero(hits);
    }
    while (i) {
        if (p[--i] == value) return i;
    }
    return n;
}
#endif

template<bool Invert, class I, class P>
constexpr I search_if(I first, I last, P pred) {
#if VIBES_AVX512
    if constexpr (bound_comparison<I, P>) {
        if (use_blocks(first, last))
            return first + scan<Invert>(std::to_address(first), last - first, pred);
    }
#endif
    for (; first != last; ++first)
        if (static_cast<bool>(pred(*first)) != Invert) break;
    return first;
}

} // namespace detail

template<class I, class T>
constexpr I find(I first, I last, const T& value) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last))
            return first + detail::scan<false>(std::to_address(first), last - first, equal_to{value});
    }
#endif
    return std::find(first, last, value);
}

template<class I, class P>
constexpr I find_if(I first, I last, P pred) {
    return detail::search_if<false>(first, last, pred);
}

template<class I, class P>
constexpr I find_if_not(I first, I last, P pred) {
    return detail::search_if<true>(first, last, pred);
}

template<class I, class P>
constexpr bool any_of(I first, I last, P pred) {
    return vibes::find_if(first, last, pred) != last;
}

template<class I, class P>
constexpr bool none_of(I first, I last, P pred) {
    return vibes::find_if(first, last, pred) == last;
}

template<class I, class P>
constexpr bool all_of(I first, I last, P pred) {
    return vibes::find_if_not(first, last, pred) == last;
}

template<class I, class P>
constexpr std::iter_difference_t<I> count_if(I first, I last, P pred) {
#if VIBES_AVX512
    if constexpr (detail::bound_comparison<I, P>) {
        if (detail::use_blocks(first, last))
            return detail::count_matches(std::to_address(first), last - first, pred);
    }
#endif
    std::iter_difference_t<I> result = 0;
    for (; first != last; ++first) result += static_cast<bool>(pred(*first));
    return result;
}

template<class I, class T>
constexpr std::iter_difference_t<I> count(I first, I last, const T& value) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last))
            return detail::count_matches(std::to_address(first), last - first, equal_to{value});
    }
#endif
    return std::count(first, last, value);
}

template<class I, class J>
constexpr std::pair<I, J> mismatch(I first, I last, J second) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, J>) {
        if (detail::use_blocks(first, last)) {
            const auto i = detail::compare_ranges<true>(std::to_address(first),
                                                        std::to_address(second), last - first);
            return {first + i, second + i};
        }
    }
#endif
    return std::mismatch(first, last, second);
}

template<class I, class J>
constexpr std::pair<I, J> mismatch(I first, I last, J second, J end) {
    if constexpr (std::random_access_iterator<I> && std::random_access_iterator<J>) {
        auto n = last - first;
        if (end - second < n) n = end - second;
        return vibes::mismatch(first, first + n, second);
    }
    return std::mismatch(first, last, second, end);
}

template<class I, class J, class P>
constexpr std::pair<I, J> mismatch(I a, I b, J c, P pred) {
    return std::mismatch(a, b, c, pred);
}

template<class I, class J, class P>
constexpr std::pair<I, J> mismatch(I a, I b, J c, J d, P pred) {
    return std::mismatch(a, b, c, d, pred);
}

template<class I, class J>
constexpr bool equal(I first, I last, J second) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, J>) {
        if (detail::use_blocks(first, last))
            return vibes::mismatch(first, last, second).first == last;
    }
#endif
    return std::equal(first, last, second);
}

template<class I, class J>
constexpr bool equal(I first, I last, J second, J end) {
    if constexpr (std::random_access_iterator<I> && std::random_access_iterator<J>)
        return last - first == end - second && vibes::equal(first, last, second);
    return std::equal(first, last, second, end);
}

template<class I, class J, class P>
constexpr bool equal(I a, I b, J c, P pred) {
    return std::equal(a, b, c, pred);
}

template<class I, class J, class P>
constexpr bool equal(I a, I b, J c, J d, P pred) {
    return std::equal(a, b, c, d, pred);
}

template<class I>
constexpr I adjacent_find(I first, I last) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I>) {
        if (detail::use_blocks(first, last)) {
            const auto p = std::to_address(first);
            const auto n = static_cast<std::size_t>(last - first - 1);
            const auto i = detail::compare_ranges<false>(p, p + 1, n);
            return i == n ? last : first + i;
        }
    }
#endif
    return std::adjacent_find(first, last);
}

template<class I, class P>
constexpr I adjacent_find(I first, I last, P pred) {
    return std::adjacent_find(first, last, pred);
}

// Reduce values independently of indices. The compiler can lower these loops to
// packed integer min/max. A second mask scan recovers the specified tie position.
template<class I>
constexpr I min_element(I first, I last) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I>) {
        if (detail::use_blocks(first, last)) {
            const auto p = std::to_address(first);
            auto value = p[0];
            for (std::iter_difference_t<I> i = 1; i < last - first; ++i) value = std::min(value, p[i]);
            return vibes::find(first, last, value);
        }
    }
#endif
    return std::min_element(first, last);
}

template<class I>
constexpr I max_element(I first, I last) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I>) {
        if (detail::use_blocks(first, last)) {
            const auto p = std::to_address(first);
            auto value = p[0];
            for (std::iter_difference_t<I> i = 1; i < last - first; ++i) value = std::max(value, p[i]);
            return vibes::find(first, last, value);
        }
    }
#endif
    return std::max_element(first, last);
}

template<class I>
constexpr std::pair<I, I> minmax_element(I first, I last) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I>) {
        if (detail::use_blocks(first, last)) {
            const auto p = std::to_address(first);
            auto lo = p[0], hi = p[0];
            for (std::iter_difference_t<I> i = 1; i < last - first; ++i) {
                lo = std::min(lo, p[i]);
                hi = std::max(hi, p[i]);
            }
            return {vibes::find(first, last, lo), first + detail::last_equal(p, last - first, hi)};
        }
    }
#endif
    return std::minmax_element(first, last);
}

template<class I, class Compare>
constexpr I min_element(I first, I last, Compare comp) { return std::min_element(first, last, comp); }

template<class I, class Compare>
constexpr I max_element(I first, I last, Compare comp) { return std::max_element(first, last, comp); }

template<class I, class Compare>
constexpr std::pair<I, I> minmax_element(I first, I last, Compare comp) {
    return std::minmax_element(first, last, comp);
}

template<class I, class O, class P>
constexpr O copy_if(I first, I last, O out, P pred) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, O> && detail::bound_comparison<I, P> &&
                  detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last))
            return out + detail::compact<false>(std::to_address(first), last - first,
                                                std::to_address(out), pred);
    }
#endif
    for (; first != last; ++first)
        if (pred(*first)) *out++ = *first;
    return out;
}

template<class I, class O, class P>
constexpr O remove_copy_if(I first, I last, O out, P pred) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, O> && detail::bound_comparison<I, P> &&
                  detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last))
            return out + detail::compact<true>(std::to_address(first), last - first,
                                               std::to_address(out), pred);
    }
#endif
    return std::remove_copy_if(first, last, out, pred);
}

template<class I, class O, class T>
constexpr O remove_copy(I first, I last, O out, const T& value) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, O> && std::same_as<T, std::iter_value_t<I>> &&
                  detail::can_compress<T>) {
        if (detail::use_blocks(first, last) &&
            !detail::aliases(value, std::to_address(out), last - first))
            return vibes::remove_copy_if(first, last, out, equal_to{value});
    }
#endif
    return std::remove_copy(first, last, out, value);
}

template<class I, class P>
constexpr I remove_if(I first, I last, P pred) {
#if VIBES_AVX512
    if constexpr (detail::bound_comparison<I, P> && detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last)) {
            auto p = std::to_address(first);
            return first + detail::compact<true>(p, last - first, p, pred);
        }
    }
#endif
    return std::remove_if(first, last, pred);
}

template<class I, class T>
constexpr I remove(I first, I last, const T& value) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I> && std::same_as<T, std::iter_value_t<I>> &&
                  detail::can_compress<T>) {
        if (detail::use_blocks(first, last) &&
            !detail::aliases(value, std::to_address(first), last - first))
            return vibes::remove_if(first, last, equal_to{value});
    }
#endif
    return std::remove(first, last, value);
}

template<class I>
constexpr I unique(I first, I last) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I> && detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last)) {
            auto p = std::to_address(first);
            return first + detail::unique_values(p, last - first, p);
        }
    }
#endif
    return std::unique(first, last);
}

template<class I, class P>
constexpr I unique(I first, I last, P pred) { return std::unique(first, last, pred); }

template<class I, class O>
constexpr O unique_copy(I first, I last, O out) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, O> && detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last))
            return out + detail::unique_values(std::to_address(first), last - first, std::to_address(out));
    }
#endif
    return std::unique_copy(first, last, out);
}

template<class I, class O, class P>
constexpr O unique_copy(I first, I last, O out, P pred) {
    return std::unique_copy(first, last, out, pred);
}

template<class I, class P, class T>
constexpr void replace_if(I first, I last, P pred, const T& value) {
#if VIBES_AVX512
    if constexpr (detail::bound_comparison<I, P> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last) &&
            !detail::aliases(value, std::to_address(first), last - first))
            return detail::replace_matches(std::to_address(first), last - first, pred, value);
    }
#endif
    for (; first != last; ++first)
        if (pred(*first)) *first = value;
}

template<class I, class T>
constexpr void replace(I first, I last, const T& before, const T& after) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last) &&
            !detail::aliases(before, std::to_address(first), last - first))
            return vibes::replace_if(first, last, equal_to{before}, after);
    }
#endif
    std::replace(first, last, before, after);
}

// Leave bulk moves to the library's overlap-aware primitive. Keep simple loops
// visible to the compiler so it can specialise the actual operation and type.
template<class I, class O>
constexpr O copy(I first, I last, O out) {
    return std::copy(first, last, out);
}

template<class I, class T>
constexpr void fill(I first, I last, const T& value) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last)) {
            detail::generate_blocks<false>(std::to_address(first), last - first, value);
            return;
        }
    }
#endif
    std::fill(first, last, value);
}

template<class I, class F>
constexpr F for_each(I first, I last, F f) {
    for (; first != last; ++first) f(*first);
    return f;
}

template<class I, class O, class F>
constexpr O transform(I first, I last, O out, F f) {
    for (; first != last; ++first, ++out) *out = f(*first);
    return out;
}

template<class I, class J, class O, class F>
constexpr O transform(I first, I last, J second, O out, F f) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, J> && detail::same_integers<I, O> &&
                  detail::lane_operation<std::iter_value_t<I>, F>) {
        if (detail::use_blocks(first, last)) {
            const auto n = last - first;
            auto* p = std::to_address(out);
            if (!detail::writes_ahead(std::to_address(first), p, n) &&
                !detail::writes_ahead(std::to_address(second), p, n)) {
                detail::transform_blocks<std::iter_value_t<I>, F>(
                    std::to_address(first), std::to_address(second), p, n);
                return out + n;
            }
        }
    }
#endif
    for (; first != last; ++first, ++second, ++out) *out = f(*first, *second);
    return out;
}

template<class O, class Size, class T>
constexpr O fill_n(O out, Size count, const T& value) {
    if constexpr (detail::integer_range<O> && std::integral<Size>) {
        if (count <= 0) return out;
        const auto end = out + static_cast<std::iter_difference_t<O>>(count);
        vibes::fill(out, end, value);
        return end;
    } else {
        return std::fill_n(out, count, value);
    }
}

template<class I>
constexpr void reverse(I first, I last) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I>) {
        using T = std::iter_value_t<I>;
        constexpr auto w = static_cast<std::iter_difference_t<I>>(detail::width<T>);
        if (!std::is_constant_evaluated()) {
            while (last - first >= 2 * w) {
                last -= w;
                const auto left = detail::reversed(std::to_address(first));
                const auto right = detail::reversed(std::to_address(last));
                _mm512_storeu_si512(std::to_address(first), right);
                _mm512_storeu_si512(std::to_address(last), left);
                first += w;
            }
        }
    }
#endif
    std::reverse(first, last);
}

template<class I, class O>
constexpr O reverse_copy(I first, I last, O out) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, O>) {
        constexpr auto w = static_cast<std::iter_difference_t<I>>(detail::width<std::iter_value_t<I>>);
        if (!std::is_constant_evaluated()) {
            while (last - first >= w) {
                last -= w;
                _mm512_storeu_si512(std::to_address(out), detail::reversed(std::to_address(last)));
                out += w;
            }
        }
    }
#endif
    return std::reverse_copy(first, last, out);
}

template<class I, class J>
constexpr J swap_ranges(I first, I last, J second) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, J>) {
        constexpr auto w = static_cast<std::iter_difference_t<I>>(detail::width<std::iter_value_t<I>>);
        if (!std::is_constant_evaluated()) {
            while (last - first >= w) {
                auto* a = std::to_address(first);
                auto* b = std::to_address(second);
                const auto x = _mm512_loadu_si512(a);
                _mm512_storeu_si512(a, _mm512_loadu_si512(b));
                _mm512_storeu_si512(b, x);
                first += w;
                second += w;
            }
        }
    }
#endif
    return std::swap_ranges(first, last, second);
}

template<class I, class O, class P, class T>
constexpr O replace_copy_if(I first, I last, O out, P pred, const T& value) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, O> && detail::bound_comparison<I, P> &&
                  std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last) && !detail::aliases(value, std::to_address(out), last - first)) {
            detail::replace_to(std::to_address(first), last - first, std::to_address(out), pred, value);
            return out + (last - first);
        }
    }
#endif
    return std::replace_copy_if(first, last, out, pred, value);
}

template<class I, class O, class T>
constexpr O replace_copy(I first, I last, O out, const T& before, const T& after) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, O> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last) && !detail::aliases(before, std::to_address(out), last - first))
            return vibes::replace_copy_if(first, last, out, equal_to{before}, after);
    }
#endif
    return std::replace_copy(first, last, out, before, after);
}

template<class I, class A, class B, class P>
constexpr std::pair<A, B> partition_copy(I first, I last, A yes, B no, P pred) {
#if VIBES_AVX512
    if constexpr (detail::same_integers<I, A> && detail::same_integers<I, B> &&
                  detail::bound_comparison<I, P> && detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last)) {
            const auto n = last - first;
            const auto taken = detail::split_copy(std::to_address(first), n, std::to_address(yes),
                                                   std::to_address(no), pred);
            return {yes + taken, no + (n - taken)};
        }
    }
#endif
    return std::partition_copy(first, last, yes, no, pred);
}

template<class I, class P>
constexpr bool is_partitioned(I first, I last, P pred) {
    if constexpr (detail::bound_comparison<I, P>) {
        const auto split = vibes::find_if_not(first, last, pred);
        return split == last || vibes::none_of(split + 1, last, pred);
    }
    return std::is_partitioned(first, last, pred);
}

template<class I, class Compare = std::less<>>
constexpr I is_sorted_until(I first, I last, Compare comp = {}) {
#if VIBES_AVX512
    using T = std::iter_value_t<I>;
    if constexpr (detail::integer_range<I> && (detail::standard_op<Compare, std::less, T> ||
                                              detail::standard_op<Compare, std::greater, T>)) {
        if (detail::use_blocks(first, last)) {
            const auto* p = std::to_address(first);
            const auto n = static_cast<std::size_t>(last - first - 1);
            const auto i = detail::first_match<false>(p + 1, n, [=](__m512i x, std::size_t j) {
                const auto prev = detail::load_tail(p + j, detail::active(std::min(n - j, detail::width<T>)));
                if constexpr (detail::standard_op<Compare, std::less, T>) return detail::below<T>(x, prev);
                else return detail::below<T>(prev, x);
            });
            return first + (i + 1);
        }
    }
#endif
    return std::is_sorted_until(first, last, comp);
}

template<class I, class Compare = std::less<>>
constexpr bool is_sorted(I first, I last, Compare comp = {}) {
    return vibes::is_sorted_until(first, last, comp) == last;
}

template<class I, class J>
constexpr bool lexicographical_compare(I a, I b, J c, J d) {
    if constexpr (detail::same_integers<I, J>) {
        const auto [x, y] = vibes::mismatch(a, b, c, d);
        return y != d && (x == b || *x < *y);
    }
    return std::lexicographical_compare(a, b, c, d);
}

template<class I, class J, class Compare>
constexpr bool lexicographical_compare(I a, I b, J c, J d, Compare comp) {
    return std::lexicographical_compare(a, b, c, d, comp);
}

// Remaining C++20 classic algorithms use the host library.
using std::for_each_n;
using std::iter_swap;
using std::find_end;
using std::find_first_of;
using std::search;
using std::search_n;

using std::copy_n;
using std::copy_backward;
using std::move;
using std::move_backward;
using std::generate;
using std::generate_n;
using std::rotate;
using std::rotate_copy;
using std::shift_left;
using std::shift_right;
using std::shuffle;
using std::sample;

using std::partition;
using std::stable_partition;
using std::partition_point;

using std::stable_sort;
using std::partial_sort;
using std::partial_sort_copy;
using std::nth_element;

using std::lower_bound;
using std::upper_bound;
using std::equal_range;
using std::binary_search;

using std::merge;
using std::inplace_merge;
using std::includes;
using std::set_difference;
using std::set_intersection;
using std::set_symmetric_difference;
using std::set_union;

using std::push_heap;
using std::pop_heap;
using std::make_heap;
using std::sort_heap;
using std::is_heap;
using std::is_heap_until;

using std::min;
using std::max;
using std::minmax;
using std::clamp;
using std::lexicographical_compare_three_way;
using std::is_permutation;
using std::next_permutation;
using std::prev_permutation;

} // namespace vibes
