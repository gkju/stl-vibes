#pragma once

#include "detail/sequence.hpp"
#include "sort.hpp"
#include "detail/sorted.hpp"
#include "detail/selection.hpp"
#include "detail/bit_vector.hpp"
#include "detail/extremes.hpp"
#include "detail/failure.hpp"
#include "detail/keys.hpp"
#include "detail/predicate.hpp"

#include <algorithm>
#if __has_include(<execution>)
#include <execution>
#endif
#include <functional>
#include <memory>
#include <utility>

namespace vibes {
namespace detail {

#if VIBES_LANES
// Avoid forming a potentially out-of-range destination end for filtering operations.
template<class K, class T>
bool aliases(const K& value, T* dest, std::size_t n) {
    const auto offset = reinterpret_cast<std::uintptr_t>(&value) -
                        reinterpret_cast<std::uintptr_t>(dest);
    return offset / sizeof(T) < n;
}
#endif

template<bool Invert, class I, class P>
constexpr I search_if(I first, I last, P pred) {
#if VIBES_LANES
    if constexpr (bound_comparison<I, P>) {
        if (use_lanes(first, last, search_start))
            return first + scan<Invert>(std::to_address(first), last - first, pred);
    }
#endif
    // The host's loop is unrolled, and up to twice as fast as a plain one.
    if constexpr (Invert) return std::find_if_not(first, last, std::move(pred));
    else return std::find_if(first, last, std::move(pred));
}

} // namespace detail

template<class I, class T>
constexpr I find(I first, I last, const T& value) {
#if VIBES_LANES
    if constexpr (detail::keyed_range<I, T>) {
        if (detail::use_lanes(first, last, detail::search_start)) {
            std::iter_value_t<I> key;
            if (!detail::exact_key(value, key)) return last;
            return first + detail::scan<false>(std::to_address(first), last - first, equal_to{key});
        }
    } else if constexpr (detail::reversed_range<I, T>) {
        // The last match of the range underneath.
        if (detail::use_lanes(first, last, detail::search_start)) {
            std::iter_value_t<I> key;
            if (!detail::exact_key(value, key)) return last;
            const auto n = static_cast<std::size_t>(last - first);
            const auto i = detail::last_equal(std::to_address(last.base()), n, key);
            return i == n ? last : first + static_cast<std::iter_difference_t<I>>(n - 1 - i);
        }
    }
#endif
    if constexpr (detail::bit_range<I> && std::is_arithmetic_v<T>) {
        if (value != false && value != true) return last; // libc++ would search for true.
#if VIBES_BIT_VECTOR
        if (!std::is_constant_evaluated()) return detail::find_bit(first, last, value != false);
#endif
    }
#ifdef _LIBCPP_VERSION
    else if constexpr (detail::value_beside_bits<I, T>)
        return std::find_if(first, last, [&value](const auto& x) -> bool { return x == value; });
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
#if VIBES_LANES
    if constexpr (detail::bound_comparison<I, P> && detail::counts_lanes<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::count_start<std::iter_value_t<I>>))
            return detail::count_matches(std::to_address(first), last - first, pred);
    } else if constexpr (detail::block_predicate<I, P> && sizeof(std::iter_value_t<I>) <= 2) {
        // Compilers count in the result type, so narrow elements waste most of each vector.
        if (detail::use_lanes(first, last, detail::count_start<std::iter_value_t<I>>)) return detail::count_blocks(first, last, pred);
    }
#endif
    std::iter_difference_t<I> result = 0;
    // GCC vectorises this form for floats too, unlike adding the answers.
    for (; first != last; ++first)
        if (pred(*first)) ++result;
    return result;
}

template<class I, class T>
constexpr std::iter_difference_t<I> count(I first, I last, const T& value) {
#if VIBES_LANES
    if constexpr (detail::keyed_range<I, T> && detail::counts_lanes<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::count_start<std::iter_value_t<I>>)) {
            std::iter_value_t<I> key;
            if (!detail::exact_key(value, key)) return 0;
            return detail::count_matches(std::to_address(first), last - first, equal_to{key});
        }
    }
#endif
    if constexpr (detail::bit_range<I> && std::is_arithmetic_v<T>) {
        if (value != false && value != true) return 0;
#if VIBES_BIT_VECTOR
        if (!std::is_constant_evaluated()) {
            const auto ones = detail::count_ones(first, last);
            return value ? ones : (last - first) - ones;
        }
#endif
    }
#ifdef _LIBCPP_VERSION
    else if constexpr (detail::value_beside_bits<I, T>)
        return std::count_if(first, last, [&value](const auto& x) -> bool { return x == value; });
#endif
    return std::count(first, last, value);
}

template<class I, class J>
constexpr std::pair<I, J> mismatch(I first, I last, J second) {
#if VIBES_LANES
    if constexpr (detail::same_lanes<I, J>) {
        if (detail::use_lanes(first, last, detail::mismatch_start)) {
            const auto i = detail::compare_ranges<true>(std::to_address(first),
                                                        std::to_address(second), last - first);
            return {first + i, second + i};
        }
#if defined(__clang__) && !VIBES_AVX512
        // Knowing that there are few bytes, Clang compares them one by one, at half the speed.
        if (sizeof(std::iter_value_t<I>) == 1 && !std::is_constant_evaluated()) {
            auto n = last - first;
            asm("" : "+r"(n));
            return std::mismatch(first, first + n, second);
        }
#endif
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
#if VIBES_LANES
    // Libraries compare integers with memcmp. In glibc that is as fast or faster.
#ifdef __GLIBC__
    constexpr bool library = std::integral<std::iter_value_t<I>>;
#else
    constexpr bool library = false;
#endif
    if constexpr (detail::same_lanes<I, J> && !library) {
        if (detail::use_lanes(first, last, detail::compare_start))
            return vibes::mismatch(first, last, second).first == last;
    }
#endif
#if VIBES_BIT_VECTOR
    if constexpr (detail::bit_range<I> && detail::bit_range<J>) {
        if (!std::is_constant_evaluated()) return detail::same_bits(first, last, second);
    }
#endif
#if VIBES_WRONG_BIT_EQUAL
    if constexpr (detail::bit_range<I> && detail::bit_range<J>)
        return std::equal(first, last, second, [](bool a, bool b) { return a == b; });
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
#if VIBES_WRONG_BIT_EQUAL
    if constexpr (detail::bit_range<I> && detail::bit_range<J>) return std::equal(a, b, c, detail::other_type(pred));
#endif
    return std::equal(a, b, c, pred);
}

template<class I, class J, class P>
constexpr bool equal(I a, I b, J c, J d, P pred) {
#if VIBES_WRONG_BIT_EQUAL
    if constexpr (detail::bit_range<I> && detail::bit_range<J>) return std::equal(a, b, c, d, detail::other_type(pred));
#endif
    return std::equal(a, b, c, d, pred);
}

template<class I>
constexpr I adjacent_find(I first, I last) {
#if VIBES_LANES
    if constexpr (detail::lane_range<I>) {
        if (detail::use_lanes(first, last, detail::adjacent_start<std::iter_value_t<I>>)) {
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

// A NaN breaks the ordering these three require. Yet min_element and max_element
// have an obvious answer, the one std gives: a leading NaN wins, later ones never do.
template<class I, class C = std::less<>>
constexpr I min_element(I first, I last, C comp = {}) {
#if VIBES_LANES
    if constexpr (detail::ordered_lanes<I, C>) {
        if (detail::use_lanes(first, last, detail::extremes_start<std::iter_value_t<I>>)) {
            constexpr bool max = detail::sorting::sorts_down<C, std::iter_value_t<I>>;
            return first + detail::extreme_index<max>(std::to_address(first), last - first);
        }
    }
#endif
    return std::min_element(first, last, comp);
}

template<class I, class C = std::less<>>
constexpr I max_element(I first, I last, C comp = {}) {
#if VIBES_LANES
    if constexpr (detail::ordered_lanes<I, C>) {
        if (detail::use_lanes(first, last, detail::extremes_start<std::iter_value_t<I>>)) {
            constexpr bool max = detail::sorting::sorts_up<C, std::iter_value_t<I>>;
            return first + detail::extreme_index<max>(std::to_address(first), last - first);
        }
    }
#endif
    return std::max_element(first, last, comp);
}

template<class I, class C = std::less<>>
constexpr std::pair<I, I> minmax_element(I first, I last, C comp = {}) {
#if VIBES_LANES
    if constexpr (detail::ordered_lanes<I, C>) {
        if (detail::use_lanes(first, last, detail::both_extremes_start<std::iter_value_t<I>>)) {
            using T = std::iter_value_t<I>;
            constexpr bool down = detail::sorting::sorts_down<C, T>;
            const auto p = std::to_address(first);
            if (detail::is_number(*p)) {
                const auto n = static_cast<std::size_t>(last - first);
#if VIBES_AVX512
                const auto [i, j] = n <= 64 ? detail::extreme_indices_short<down>(p, n) : detail::extreme_indices_far<down>(p, n);
#else
                const auto [i, j] = detail::extreme_indices<down>(p, n);
#endif
                return {first + static_cast<std::iter_difference_t<I>>(i), first + static_cast<std::iter_difference_t<I>>(j)};
            }
        }
    }
#endif
    return std::minmax_element(first, last, comp);
}

template<class I, class O, class P>
constexpr O copy_if(I first, I last, O out, P pred) {
#if VIBES_LANES
    if constexpr (detail::same_lanes<I, O> && detail::bound_comparison<I, P> &&
                  detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::filter_start<std::iter_value_t<I>, detail::filter::known_copy>))
            return out + detail::compact<false>(std::to_address(first), last - first,
                                                std::to_address(out), pred);
    } else if constexpr (detail::same_lanes<I, O> && detail::block_predicate<I, P> &&
                         detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::filter_start<std::iter_value_t<I>, detail::filter::any_copy>))
            return detail::after(out, detail::filter_blocks<false>(first, last - first, std::to_address(out), pred));
    }
#endif
    for (; first != last; ++first)
        if (pred(*first)) *out++ = *first;
    return out;
}

template<class I, class O, class P>
constexpr O remove_copy_if(I first, I last, O out, P pred) {
#if VIBES_LANES
    if constexpr (detail::same_lanes<I, O> && detail::bound_comparison<I, P> &&
                  detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::filter_start<std::iter_value_t<I>, detail::filter::known_copy>))
            return out + detail::compact<true>(std::to_address(first), last - first,
                                               std::to_address(out), pred);
    } else if constexpr (detail::same_lanes<I, O> && detail::block_predicate<I, P> &&
                         detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::filter_start<std::iter_value_t<I>, detail::filter::any_copy>))
            return detail::after(out, detail::filter_blocks<true>(first, last - first, std::to_address(out), pred));
    }
#endif
    return std::remove_copy_if(first, last, out, pred);
}

template<class I, class O, class T>
constexpr O remove_copy(I first, I last, O out, const T& value) {
#if VIBES_LANES
    if constexpr (detail::same_lanes<I, O> && detail::keyed_range<I, T> &&
                  detail::can_compress<std::iter_value_t<I>>) {
        std::iter_value_t<I> key;
        if (detail::use_lanes(first, last, detail::filter_start<std::iter_value_t<I>, detail::filter::known_copy>) &&
            !detail::aliases(value, std::to_address(out), last - first)) {
            if (!detail::exact_key(value, key)) return std::copy(first, last, out);
            return vibes::remove_copy_if(first, last, out, equal_to{key});
        }
    }
#endif
    return std::remove_copy(first, last, out, value);
}

template<class I, class P>
constexpr I remove_if(I first, I last, P pred) {
#if VIBES_LANES
    if constexpr (detail::bound_comparison<I, P> && detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::filter_start<std::iter_value_t<I>, detail::filter::known>)) {
            auto p = std::to_address(first);
            return first + detail::compact<true, true>(p, last - first, p, pred);
        }
    } else if constexpr (detail::block_predicate<I, P> && detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::filter_start<std::iter_value_t<I>, detail::filter::any>))
            return first + detail::filter_blocks<true>(first, last - first, std::to_address(first), pred);
    }
#endif
    return std::remove_if(first, last, pred);
}

template<class I, class T>
constexpr I remove(I first, I last, const T& value) {
#if VIBES_LANES
    if constexpr (detail::keyed_range<I, T> && detail::can_compress<std::iter_value_t<I>>) {
        std::iter_value_t<I> key;
        if (detail::use_lanes(first, last, detail::filter_start<std::iter_value_t<I>, detail::filter::known>) &&
            !detail::aliases(value, std::to_address(first), last - first)) {
            if (!detail::exact_key(value, key)) return last;
            return vibes::remove_if(first, last, equal_to{key});
        }
    }
#endif
#ifdef _LIBCPP_VERSION
    if constexpr (detail::value_beside_bits<I, T>)
        return std::remove_if(first, last, [&value](const auto& x) -> bool { return x == value; });
#endif
    return std::remove(first, last, value);
}

template<class I>
constexpr I unique(I first, I last) {
#if VIBES_LANES
    if constexpr (detail::lane_range<I> && detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::filter_start<std::iter_value_t<I>, detail::filter::unique>)) {
            auto p = std::to_address(first);
            return first + detail::unique_values<true>(p, last - first, p);
        }
    }
#endif
    return std::unique(first, last);
}

template<class I, class P>
constexpr I unique(I first, I last, P pred) { return std::unique(first, last, pred); }

template<class I, class O>
constexpr O unique_copy(I first, I last, O out) {
#if VIBES_LANES
    if constexpr (detail::same_lanes<I, O> && detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::filter_start<std::iter_value_t<I>, detail::filter::unique_copy>))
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
#if VIBES_LANES
    // Compilers do as well on 32 and 64 bits, and better on short ranges.
    if constexpr (detail::bound_comparison<I, P> && std::same_as<T, std::iter_value_t<I>> && sizeof(T) < 4) {
        if (detail::use_lanes(first, last, detail::output_start) &&
            !detail::aliases(value, std::to_address(first), last - first))
            return detail::replace_matches(std::to_address(first), last - first, pred, value);
    }
#endif
    for (; first != last; ++first)
        if (pred(*first)) *first = value;
}

template<class I, class T>
constexpr void replace(I first, I last, const T& before, const T& after) {
#if VIBES_LANES
    if constexpr (detail::keyed_range<I, T> && !(std::same_as<T, std::iter_value_t<I>> && sizeof(T) >= 4)) {
        // The new value is converted once. Both may live inside the range.
        std::iter_value_t<I> key;
        if (detail::use_lanes(first, last, detail::output_start) &&
            !detail::aliases(before, std::to_address(first), last - first) &&
            !detail::aliases(after, std::to_address(first), last - first)) {
            if (detail::exact_key(before, key))
                vibes::replace_if(first, last, equal_to{key}, static_cast<std::iter_value_t<I>>(after));
            return;
        }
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
    // Compilers use half as wide vectors unless told not to. Bytes go to memset().
    if constexpr (detail::lane_range<I> && std::same_as<T, std::iter_value_t<I>> && sizeof(T) > 1) {
        if (detail::use_lanes(first, last, detail::fill_start<T>))
            return detail::fill_blocks(std::to_address(first), last - first, value);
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
#if VIBES_AVX512
    if constexpr (detail::same_lanes<I, O> && detail::unary_operation<std::iter_value_t<I>, F>) {
        if (detail::use_lanes(first, last, detail::output_start) &&
            !detail::writes_ahead(std::to_address(first), std::to_address(out), last - first)) {
            detail::transform_blocks<std::iter_value_t<I>, F>(std::to_address(first), std::to_address(out), last - first);
            return out + (last - first);
        }
    }
#endif
    for (; first != last; ++first, (void)++out) *out = f(*first);
    return out;
}

template<class I, class J, class O, class F>
constexpr O transform(I first, I last, J second, O out, F f) {
#if VIBES_AVX512
    if constexpr (detail::same_lanes<I, J> && detail::same_lanes<I, O> &&
                  detail::lane_operation<std::iter_value_t<I>, F>) {
        if (detail::use_lanes(first, last, detail::output_start)) {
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
    for (; first != last; ++first, (void)++second, (void)++out) *out = f(*first, *second);
    return out;
}

template<class O, class Size, class T>
constexpr O fill_n(O out, Size count, const T& value) {
    if constexpr (detail::lane_range<O> && std::integral<Size>) {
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
    if constexpr (detail::lane_range<I>) {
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
    if constexpr (detail::same_lanes<I, O>) {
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
    if constexpr (detail::same_lanes<I, J>) {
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
    if constexpr (detail::same_lanes<I, O> && detail::bound_comparison<I, P> &&
                  std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::output_start) && !detail::aliases(value, std::to_address(out), last - first)) {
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
    if constexpr (detail::same_lanes<I, O> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last, detail::output_start) && !detail::aliases(before, std::to_address(out), last - first))
            return vibes::replace_copy_if(first, last, out, equal_to{before}, after);
    }
#endif
    return std::replace_copy(first, last, out, before, after);
}

template<class I, class A, class B, class P>
constexpr std::pair<A, B> partition_copy(I first, I last, A yes, B no, P pred) {
#if VIBES_AVX512
    if constexpr (detail::same_lanes<I, A> && detail::same_lanes<I, B> &&
                  detail::bound_comparison<I, P> && detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last)) {
            const auto n = last - first;
            const auto taken = detail::split_copy(std::to_address(first), n, std::to_address(yes),
                                                   std::to_address(no), pred);
            return {yes + taken, no + (n - taken)};
        }
    } else if constexpr (detail::same_lanes<I, A> && detail::same_lanes<I, B> &&
                         detail::block_predicate<I, P> && detail::can_compress<std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last)) {
            const auto n = static_cast<std::size_t>(last - first);
            const auto taken = detail::split_blocks(first, n, std::to_address(yes), std::to_address(no), pred);
            return {detail::after(yes, taken), detail::after(no, n - taken)};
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
#if VIBES_LANES
    using T = std::iter_value_t<I>;
    if constexpr (detail::lane_range<I> && (detail::standard_op<Compare, std::less, T> ||
                                              detail::standard_op<Compare, std::greater, T>)) {
        if (detail::use_lanes(first, last, detail::sorted_start<T>)) {
            const auto* p = std::to_address(first);
            const auto n = static_cast<std::size_t>(last - first - 1);
#if !VIBES_AVX512
            return first + (detail::first_descent<detail::standard_op<Compare, std::greater, T>>(p, n) + 1);
#else
            const auto i = detail::first_match<false>(p + 1, n, [=](__m512i x, std::size_t j) {
                const auto prev = n - j >= detail::width<T> ? _mm512_loadu_si512(p + j)
                    : detail::load_tail(p + j, detail::active(n - j));
                if constexpr (detail::standard_op<Compare, std::less, T>) return detail::below<T>(x, prev);
                else return detail::below<T>(prev, x);
            });
            return first + (i + 1);
#endif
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
constexpr bool lexicographical_compare(I a, I ae, J b, J be) {
#if VIBES_AVX512
    // std compares unsigned bytes with memcmp, which is as fast.
    if constexpr (detail::same_lanes<I, J> &&
                  !(sizeof(std::iter_value_t<I>) == 1 && std::unsigned_integral<std::iter_value_t<I>>)) {
        const auto n = std::min<std::ptrdiff_t>(ae - a, be - b);
        if (detail::use_lanes(a, a + n, detail::compare_start)) {
            // Unordered pairs do not decide, so NaN is skipped like an equal element.
            const auto i = static_cast<std::ptrdiff_t>(
                detail::first_ordered_difference(std::to_address(a), std::to_address(b), static_cast<std::size_t>(n)));
            if (i != n) return a[i] < b[i];
            return ae - a < be - b;
        }
    }
#endif
    return std::lexicographical_compare(a, ae, b, be);
}

template<class I, class J, class Compare>
constexpr bool lexicographical_compare(I a, I ae, J b, J be, Compare comp) {
    if constexpr (detail::same_lanes<I, J>) {
        if constexpr (detail::sorting::sorts_up<Compare, std::iter_value_t<I>>)
            return vibes::lexicographical_compare(a, ae, b, be);
    }
    return std::lexicographical_compare(a, ae, b, be, comp);
}

template<class I>
constexpr I rotate(I first, I middle, I last) {
    if constexpr (detail::lane_range<I>) {
        if (middle == first) return last;
        if (middle == last) return first;
        if (middle - first == last - middle) {
            vibes::swap_ranges(first, middle, middle);
            return middle;
        }
#if VIBES_AVX512
        if (detail::use_blocks(first, middle) && detail::use_blocks(middle, last)) {
            vibes::reverse(first, middle);
            vibes::reverse(middle, last);
            vibes::reverse(first, last);
            return first + (last - middle);
        }
#endif
    }
    return std::rotate(first, middle, last);
}

template<class I, class O>
constexpr O rotate_copy(I first, I middle, I last, O out) {
    return vibes::copy(first, middle, vibes::copy(middle, last, out));
}

template<class I, class J, class C = std::compare_three_way>
constexpr auto lexicographical_compare_three_way(I a, I ae, J b, J be, C comp = {}) -> decltype(comp(*a, *b)) {
    if constexpr (detail::same_lanes<I, J> && std::same_as<C, std::compare_three_way>) {
        // An unordered pair differs from an equal one, so here NaN does decide.
        using result = decltype(comp(*a, *b));
        const auto [x, y] = vibes::mismatch(a, ae, b, be);
        if (x != ae && y != be) return comp(*x, *y);
        return result((x != ae) <=> (y != be));
    } else {
        return std::lexicographical_compare_three_way(a, ae, b, be, comp);
    }
}

template<class I, class P>
constexpr I partition_point(I first, I last, P pred) {
    if constexpr (detail::lane_range<I> && std::same_as<P, less_than<std::iter_value_t<I>>>)
        return vibes::lower_bound(first, last, pred.value);
    else
        return std::partition_point(first, last, pred);
}

// Remaining C++20 classic algorithms use the host library.
using std::for_each_n;
using std::iter_swap;

using std::copy_n;
using std::copy_backward;
using std::move;
using std::move_backward;
using std::generate;
using std::generate_n;
using std::shuffle;
using std::sample;

using std::push_heap;
using std::pop_heap;
using std::make_heap;
using std::sort_heap;

using std::min;
using std::max;
using std::minmax;
using std::clamp;
using std::is_permutation;
using std::next_permutation;
using std::prev_permutation;

template<class I>
constexpr I shift_left(I first, I last, std::iter_difference_t<I> n) {
    return std::shift_left(first, last, n);
}

template<class I>
constexpr I shift_right(I first, I last, std::iter_difference_t<I> n) {
    return std::shift_right(first, last, n);
}

// The host does the scheduling for explicit policies.
// Constrain the leading argument so the iterator overloads remain unambiguous.
#if defined(__cpp_lib_execution)
#define VIBES_POLICY_OVERLOAD(name) \
    template<class Policy, class... Args> \
        requires std::is_execution_policy_v<std::remove_cvref_t<Policy>> \
    auto name(Policy&& policy, Args&&... args) \
        -> decltype(std::name(std::forward<Policy>(policy), std::forward<Args>(args)...)) { \
        return detail::or_terminate([&]() -> decltype(auto) { return std::name(std::forward<Policy>(policy), std::forward<Args>(args)...); }); \
    }

VIBES_POLICY_OVERLOAD(adjacent_find)
VIBES_POLICY_OVERLOAD(all_of)
VIBES_POLICY_OVERLOAD(any_of)
VIBES_POLICY_OVERLOAD(copy)
VIBES_POLICY_OVERLOAD(copy_if)
VIBES_POLICY_OVERLOAD(count)
VIBES_POLICY_OVERLOAD(count_if)
VIBES_POLICY_OVERLOAD(equal)
VIBES_POLICY_OVERLOAD(fill)
VIBES_POLICY_OVERLOAD(fill_n)
VIBES_POLICY_OVERLOAD(find)
VIBES_POLICY_OVERLOAD(find_end)
VIBES_POLICY_OVERLOAD(find_first_of)
VIBES_POLICY_OVERLOAD(find_if)
VIBES_POLICY_OVERLOAD(find_if_not)
VIBES_POLICY_OVERLOAD(for_each)
VIBES_POLICY_OVERLOAD(includes)
VIBES_POLICY_OVERLOAD(inplace_merge)
VIBES_POLICY_OVERLOAD(is_heap)
VIBES_POLICY_OVERLOAD(is_heap_until)
VIBES_POLICY_OVERLOAD(is_partitioned)
VIBES_POLICY_OVERLOAD(is_sorted)
VIBES_POLICY_OVERLOAD(is_sorted_until)
VIBES_POLICY_OVERLOAD(lexicographical_compare)
VIBES_POLICY_OVERLOAD(max_element)
VIBES_POLICY_OVERLOAD(merge)
VIBES_POLICY_OVERLOAD(min_element)
VIBES_POLICY_OVERLOAD(minmax_element)
VIBES_POLICY_OVERLOAD(mismatch)
VIBES_POLICY_OVERLOAD(none_of)
VIBES_POLICY_OVERLOAD(nth_element)
VIBES_POLICY_OVERLOAD(partial_sort)
VIBES_POLICY_OVERLOAD(partial_sort_copy)
VIBES_POLICY_OVERLOAD(partition)
VIBES_POLICY_OVERLOAD(partition_copy)
VIBES_POLICY_OVERLOAD(remove)
VIBES_POLICY_OVERLOAD(remove_copy)
VIBES_POLICY_OVERLOAD(remove_copy_if)
VIBES_POLICY_OVERLOAD(remove_if)
VIBES_POLICY_OVERLOAD(replace)
VIBES_POLICY_OVERLOAD(replace_copy)
VIBES_POLICY_OVERLOAD(replace_copy_if)
VIBES_POLICY_OVERLOAD(replace_if)
VIBES_POLICY_OVERLOAD(reverse)
VIBES_POLICY_OVERLOAD(reverse_copy)
VIBES_POLICY_OVERLOAD(rotate)
VIBES_POLICY_OVERLOAD(rotate_copy)
VIBES_POLICY_OVERLOAD(search)
VIBES_POLICY_OVERLOAD(search_n)
VIBES_POLICY_OVERLOAD(set_difference)
VIBES_POLICY_OVERLOAD(set_intersection)
VIBES_POLICY_OVERLOAD(set_symmetric_difference)
VIBES_POLICY_OVERLOAD(set_union)
VIBES_POLICY_OVERLOAD(sort)
VIBES_POLICY_OVERLOAD(stable_partition)
VIBES_POLICY_OVERLOAD(stable_sort)
VIBES_POLICY_OVERLOAD(swap_ranges)
VIBES_POLICY_OVERLOAD(transform)
VIBES_POLICY_OVERLOAD(unique)
VIBES_POLICY_OVERLOAD(unique_copy)

#undef VIBES_POLICY_OVERLOAD

template<class Policy, class I>
    requires std::is_execution_policy_v<std::remove_cvref_t<Policy>>
I shift_left(Policy&& policy, I first, I last, std::iter_difference_t<I> n) {
    if constexpr (requires { std::shift_left(std::forward<Policy>(policy), first, last, n); })
        return std::shift_left(std::forward<Policy>(policy), first, last, n);
    else {
        // Some C++20 libraries only provide the sequential overload. Standard
        // policies terminate on an exception from an element operation.
        return [&]() noexcept { return std::shift_left(first, last, n); }();
    }
}

template<class Policy, class I>
    requires std::is_execution_policy_v<std::remove_cvref_t<Policy>>
I shift_right(Policy&& policy, I first, I last, std::iter_difference_t<I> n) {
    if constexpr (requires { std::shift_right(std::forward<Policy>(policy), first, last, n); })
        return std::shift_right(std::forward<Policy>(policy), first, last, n);
    else {
        // Some C++20 libraries only provide the sequential overload. Standard
        // policies terminate on an exception from an element operation.
        return [&]() noexcept { return std::shift_right(first, last, n); }();
    }
}
#endif

} // namespace vibes

#include "detail/ranges_algorithm.hpp"
