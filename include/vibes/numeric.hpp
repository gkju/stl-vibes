#pragma once

#include "detail/accumulate.hpp"

#include <functional>
#include <memory>
#include <utility>

namespace vibes {

#if VIBES_AVX512
namespace detail {
template<class I, class T, class F>
concept integer_sum = integer_range<I> && std::integral<T> &&
    std::same_as<T, std::remove_cv_t<T>> && !std::same_as<T, bool> &&
    sizeof(T) >= sizeof(std::iter_value_t<I>) && sizeof(T) <= 8 &&
    (std::same_as<F, std::plus<>> || std::same_as<F, std::plus<T>>);
} // namespace detail
#endif

template<class I, class T>
constexpr void iota(I first, I last, T value) {
    for (; first != last; ++first, ++value) *first = value;
}

template<class I, class T, class F = std::plus<>>
constexpr T accumulate(I first, I last, T init, F op = {}) {
#if VIBES_AVX512
    if constexpr (detail::integer_sum<I, T, F>) {
        if (detail::use_blocks(first, last))
            return detail::accumulate_integer(std::to_address(first), last - first, init);
    }
#endif
    // Preserve the ordered recurrence for floats, user operations and conversions
    // outside the integer kernel's domain.
    for (; first != last; ++first) init = op(std::move(init), *first);
    return init;
}

template<class I, class J, class T, class Sum = std::plus<>, class Product = std::multiplies<>>
constexpr T inner_product(I first, I last, J second, T init, Sum add = {}, Product mul = {}) {
    for (; first != last; ++first, ++second)
        init = add(std::move(init), mul(*first, *second));
    return init;
}

} // namespace vibes
