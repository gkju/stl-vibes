#pragma once

#include "detail/simd.hpp"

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
    for (; first != last; ++first) *first = value;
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
    for (; first != last; ++first, ++second, ++out) *out = f(*first, *second);
    return out;
}

} // namespace vibes
