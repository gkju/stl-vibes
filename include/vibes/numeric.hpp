#pragma once

#include "detail/scan.hpp"

#if __has_include(<execution>)
#include <execution>
#endif
#include <functional>
#include <memory>
#include <numeric>
#include <utility>

namespace vibes {

#if VIBES_AVX512
namespace detail {
template<class I, class T, class F>
concept integer_sum = integer_range<I> && std::integral<T> &&
#ifdef __clang__ // Clang's own loop is faster, unless it has to widen
    (sizeof(T) > sizeof(std::iter_value_t<I>) || sizeof(T) < 4) &&
#endif
    std::same_as<T, std::remove_cv_t<T>> && !std::same_as<T, bool> &&
    sizeof(T) >= sizeof(std::iter_value_t<I>) && sizeof(T) <= 8 &&
    (std::same_as<F, std::plus<>> || std::same_as<F, std::plus<T>>);
} // namespace detail
#endif

template<class I, class T>
constexpr void iota(I first, I last, T value) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last)) {
            detail::generate_blocks<true>(std::to_address(first), last - first, value);
            return;
        }
    } else if constexpr (detail::real_range<I> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_lanes(first, last) && detail::counts_exactly(value, last - first)) {
            detail::generate_blocks<true>(std::to_address(first), last - first, value);
            return;
        }
    }
#endif
    std::iota(first, last, value);
}

template<class I, class T, class F = std::plus<>>
constexpr T accumulate(I first, I last, T init, F op = {}) {
#if VIBES_AVX512
    if constexpr (detail::integer_sum<I, T, F>) {
        if (detail::use_blocks(first, last))
            return detail::accumulate_integer(std::to_address(first), last - first, init);
    }
    if constexpr (detail::integer_range<I> && detail::word<T> && std::same_as<T, std::iter_value_t<I>> &&
                  detail::bit_operation<T, F>) {
        if (detail::use_blocks(first, last))
            return detail::reduce_words<F, std::identity>(std::to_address(first), last - first, init);
    }
#endif
    // Preserve the ordered recurrence for floats, user operations and conversions
    // outside the integer kernel's domain.
    for (; first != last; ++first) init = op(std::move(init), *first);
    return init;
}

template<class I, class J, class T, class Sum = std::plus<>, class Product = std::multiplies<>>
constexpr T inner_product(I first, I last, J second, T init, Sum add = {}, Product mul = {}) {
    // Compilers vectorise the integer loop. Without operations of its own the host
    // adds a * b in one expression, which a compiler may fuse. Keep that rounding.
    if constexpr (std::same_as<Sum, std::plus<>> && std::same_as<Product, std::multiplies<>>)
        return std::inner_product(first, last, second, std::move(init));
    else
        return std::inner_product(first, last, second, std::move(init), add, mul);
}

template<class I, class T = std::iter_value_t<I>, class Op = std::plus<>>
constexpr T reduce(I first, I last, T init = {}, Op op = {}) {
#if VIBES_AVX512
    if constexpr (detail::integer_sum<I, T, Op> && std::same_as<T, std::iter_value_t<I>>) {
        if (detail::use_blocks(first, last))
            return detail::accumulate_integer(std::to_address(first), last - first, init);
    } else if constexpr (detail::integer_range<I> && std::same_as<T, std::iter_value_t<I>> &&
                         detail::standard_op<Op, std::plus, T>) {
        return vibes::accumulate(first, last, init, op);
    }
    if constexpr (detail::integer_range<I> && detail::word<T> && std::same_as<T, std::iter_value_t<I>> &&
                  detail::bit_operation<T, Op>) {
        if (detail::use_blocks(first, last))
            return detail::reduce_words<Op, std::identity>(std::to_address(first), last - first, init);
    }
    if constexpr (detail::real_accumulator<I, T> && detail::standard_op<Op, std::plus, T>) {
        if (detail::use_blocks(first, last))
            return detail::reduce_real<false, T>(std::to_address(first), nullptr, last - first, init);
    } else if constexpr (detail::real_accumulator<I, T> && detail::regroups<T, Op>) {
        const auto n = static_cast<std::size_t>(last - first);
        if (!std::is_constant_evaluated() && n >= 4 * detail::width<T>)
            return detail::reduce_lanes(n, init, op, [p = std::to_address(first)](std::size_t i) { return p[i]; });
    }
#endif
    return std::reduce(first, last, std::move(init), op);
}

template<class I, class J, class T, class Sum, class Product>
constexpr T transform_reduce(I first, I last, J second, T init, Sum add, Product mul) {
#if VIBES_AVX512
    // Compilers vectorise the plain loop, but not every library's unrolled one.
    if constexpr (detail::integer_dot<I, J, T, Sum, Product>) return std::inner_product(first, last, second, init);
    if constexpr (detail::real_accumulator<I, T> && detail::real_accumulator<J, T> &&
                  detail::standard_op<Sum, std::plus, T> && detail::standard_op<Product, std::multiplies, T>) {
        if (detail::use_blocks(first, last))
            return detail::reduce_real<true>(std::to_address(first), std::to_address(second), last - first, init);
    } else if constexpr (detail::lane_range<I> && detail::lane_range<J> && std::floating_point<T> &&
                         sizeof(T) <= 8 && detail::regroups<T, Sum>) {
        if constexpr (std::same_as<std::invoke_result_t<Product&, std::iter_reference_t<I>, std::iter_reference_t<J>>, T>) {
            using D = std::iter_difference_t<I>;
            const auto n = static_cast<std::size_t>(last - first);
            if (!std::is_constant_evaluated() && n >= 4 * detail::width<T>)
                return detail::reduce_lanes(n, init, add, [&](std::size_t i) {
                    return mul(first[static_cast<D>(i)], second[static_cast<std::iter_difference_t<J>>(i)]);
                });
        }
    }
#endif
    return std::transform_reduce(first, last, second, std::move(init), add, mul);
}

template<class I, class J, class T>
constexpr T transform_reduce(I first, I last, J second, T init) {
    return vibes::transform_reduce(first, last, second, std::move(init), std::plus<>{}, std::multiplies<>{});
}

template<class I, class T, class Sum, class Unary>
constexpr T transform_reduce(I first, I last, T init, Sum add, Unary fn) {
#if VIBES_AVX512
    if constexpr (detail::integer_range<I> && detail::word<T> && std::same_as<T, std::iter_value_t<I>> &&
                  detail::unary_operation<T, Unary> && (detail::standard_op<Sum, std::plus, T> ||
                                                       detail::bit_operation<T, Sum>)) {
        if (detail::use_blocks(first, last))
            return detail::reduce_words<Sum, Unary>(std::to_address(first), last - first, init);
    } else if constexpr (detail::lane_range<I> && std::floating_point<T> && sizeof(T) <= 8 && detail::regroups<T, Sum>) {
        // Compilers vectorise the integer form of this loop, but may not regroup
        // a floating-point sum on their own.
        if constexpr (std::same_as<std::invoke_result_t<Unary&, std::iter_reference_t<I>>, T>) {
            const auto n = static_cast<std::size_t>(last - first);
            if (!std::is_constant_evaluated() && n >= 4 * detail::width<T>)
                return detail::reduce_lanes(n, init, add, [&](std::size_t i) {
                    return fn(first[static_cast<std::iter_difference_t<I>>(i)]);
                });
        }
    }
#endif
    return std::transform_reduce(first, last, std::move(init), add, fn);
}

template<class I, class O, class Op = std::minus<>>
constexpr O adjacent_difference(I first, I last, O out, Op op = {}) {
#if VIBES_AVX512
    using T = std::iter_value_t<I>;
    if constexpr (detail::same_lanes<I, O> && detail::standard_op<Op, std::minus, T>) {
        if (detail::use_lanes(first, last) &&
            !detail::writes_ahead(std::to_address(first), std::to_address(out), last - first)) {
            detail::differences(std::to_address(first), std::to_address(out), last - first);
            return out + (last - first);
        }
    }
#endif
    return std::adjacent_difference(first, last, out, op);
}

namespace detail {
template<bool Exclusive, class Unary = std::identity, class I, class O, class Op, class T>
constexpr bool try_scan([[maybe_unused]] I first, [[maybe_unused]] I last, [[maybe_unused]] O out, const Op&,
                        [[maybe_unused]] const T& init) {
#if VIBES_AVX512
    if constexpr (same_lanes<I, O> && std::same_as<T, std::iter_value_t<I>> &&
                  unary_operation<T, Unary> && scan_operation<T, Op>) {
        if (use_lanes(first, last) &&
            !writes_ahead(std::to_address(first), std::to_address(out), last - first)) {
            prefix_scan<Exclusive, Op, Unary>(std::to_address(first), std::to_address(out), last - first, init);
            return true;
        }
    }
#endif
    return false;
}

template<class Unary = std::identity, class I, class O, class Op>
constexpr bool scan_without_init([[maybe_unused]] I first, [[maybe_unused]] I last, [[maybe_unused]] O out,
                                 [[maybe_unused]] const Op& op) {
#if VIBES_AVX512
    using T = std::iter_value_t<I>;
    return try_scan<false, Unary>(first, last, out, op, identity_value<T, Op>());
#else
    return false;
#endif
}
} // namespace detail

template<class I, class O, class Op = std::plus<>>
constexpr O partial_sum(I first, I last, O out, Op op = {}) {
    if constexpr (detail::same_integers<I, O>) {
        if (detail::scan_without_init(first, last, out, op))
            return out + (last - first);
    }
    return std::partial_sum(first, last, out, op);
}

template<class I, class O, class Op, class T>
constexpr O inclusive_scan(I first, I last, O out, Op op, T init) {
    if constexpr (detail::same_lanes<I, O>) {
        if (detail::try_scan<false>(first, last, out, op, init)) return out + (last - first);
    }
    return std::inclusive_scan(first, last, out, op, std::move(init));
}

template<class I, class O, class Op = std::plus<>>
constexpr O inclusive_scan(I first, I last, O out, Op op = {}) {
    if constexpr (detail::same_lanes<I, O>) {
        if (detail::scan_without_init(first, last, out, op))
            return out + (last - first);
    }
    return std::inclusive_scan(first, last, out, op);
}

template<class I, class O, class T, class Op = std::plus<>>
constexpr O exclusive_scan(I first, I last, O out, T init, Op op = {}) {
    if constexpr (detail::same_lanes<I, O>) {
        if (detail::try_scan<true>(first, last, out, op, init)) return out + (last - first);
    }
    return std::exclusive_scan(first, last, out, std::move(init), op);
}

template<class I, class O, class T, class Op, class Unary>
constexpr O transform_exclusive_scan(I first, I last, O out, T init, Op op, Unary fn) {
    if constexpr (detail::same_lanes<I, O>) {
        if (detail::try_scan<true, Unary>(first, last, out, op, init)) return out + (last - first);
    }
    return std::transform_exclusive_scan(first, last, out, std::move(init), op, fn);
}

template<class I, class O, class Op, class Unary, class T>
constexpr O transform_inclusive_scan(I first, I last, O out, Op op, Unary fn, T init) {
    if constexpr (detail::same_lanes<I, O>) {
        if (detail::try_scan<false, Unary>(first, last, out, op, init)) return out + (last - first);
    }
    return std::transform_inclusive_scan(first, last, out, op, fn, std::move(init));
}

template<class I, class O, class Op, class Unary>
constexpr O transform_inclusive_scan(I first, I last, O out, Op op, Unary fn) {
    if constexpr (detail::same_lanes<I, O>) {
        if (detail::scan_without_init<Unary>(first, last, out, op)) return out + (last - first);
    }
    return std::transform_inclusive_scan(first, last, out, op, fn);
}

using std::gcd;
using std::lcm;
using std::midpoint;

// Delegate the host's scheduling and exception rules for explicit policies.
// Constrain the leading argument so the iterator overloads remain unambiguous.
#if defined(__cpp_lib_execution)
#define VIBES_POLICY_OVERLOAD(name) \
    template<class Policy, class... Args> \
        requires std::is_execution_policy_v<std::remove_cvref_t<Policy>> \
    auto name(Policy&& policy, Args&&... args) \
        -> decltype(std::name(std::forward<Policy>(policy), std::forward<Args>(args)...)) { \
        return std::name(std::forward<Policy>(policy), std::forward<Args>(args)...); \
    }

VIBES_POLICY_OVERLOAD(adjacent_difference)
VIBES_POLICY_OVERLOAD(exclusive_scan)
VIBES_POLICY_OVERLOAD(inclusive_scan)
VIBES_POLICY_OVERLOAD(reduce)
VIBES_POLICY_OVERLOAD(transform_exclusive_scan)
VIBES_POLICY_OVERLOAD(transform_inclusive_scan)
VIBES_POLICY_OVERLOAD(transform_reduce)

#undef VIBES_POLICY_OVERLOAD
#endif

} // namespace vibes

#ifdef __cpp_lib_ranges_iota
namespace vibes::ranges {
using std::ranges::iota;
using std::ranges::iota_result;
using std::ranges::out_value_result;
}
#endif
