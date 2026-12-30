#pragma once

#include "algorithm.hpp"

#include <algorithm>
#include <memory>

namespace vibes {

// Use the host's lifetime and rollback machinery for general objects. Its
// copy/move implementations can also use bulk copies for trivial types.
using std::construct_at;
using std::destroy;
using std::destroy_at;
using std::destroy_n;
using std::uninitialized_construct_using_allocator;
using std::uninitialized_copy;
using std::uninitialized_copy_n;
using std::uninitialized_default_construct;
using std::uninitialized_default_construct_n;
using std::uninitialized_fill;
using std::uninitialized_fill_n;
using std::uninitialized_move;
using std::uninitialized_move_n;
using std::uninitialized_value_construct;
using std::uninitialized_value_construct_n;

namespace detail {
template<class I>
concept writable_lanes = lane_range<I> && std::same_as<std::iter_reference_t<I>, std::iter_value_t<I>&>;

#if VIBES_AVX512
// Start every lifetime before using stores. Default-initialization of
// these scalar objects writes no bytes, and lane assignment cannot throw.
template<writable_lanes I>
void initialize_lanes(I first, I last, std::iter_value_t<I> value) {
    auto* p = std::to_address(first);
    std::uninitialized_default_construct_n(p, last - first);
    vibes::fill(p, p + (last - first), value);
}
#endif
} // namespace detail

template<detail::writable_lanes I, class T> requires std::same_as<T, std::iter_value_t<I>>
void uninitialized_fill(I first, I last, const T& value) {
#if VIBES_AVX512
    if (detail::use_blocks(first, last)) return detail::initialize_lanes(first, last, value);
#endif
    std::uninitialized_fill(first, last, value);
}

template<detail::writable_lanes I, std::integral Size, class T> requires std::same_as<T, std::iter_value_t<I>>
I uninitialized_fill_n(I first, Size n, const T& value) {
    if (n <= 0) return first;
    const auto end = first + static_cast<std::iter_difference_t<I>>(n);
    vibes::uninitialized_fill(first, end, value);
    return end;
}

template<detail::writable_lanes I>
void uninitialized_value_construct(I first, I last) {
    vibes::uninitialized_fill(first, last, std::iter_value_t<I>{});
}

template<detail::writable_lanes I, std::integral Size>
I uninitialized_value_construct_n(I first, Size n) {
    return vibes::uninitialized_fill_n(first, n, std::iter_value_t<I>{});
}

namespace ranges {
using std::ranges::construct_at;
using std::ranges::destroy;
using std::ranges::destroy_at;
using std::ranges::destroy_n;
using std::ranges::uninitialized_copy;
using std::ranges::uninitialized_copy_n;
using std::ranges::uninitialized_copy_n_result;
using std::ranges::uninitialized_copy_result;
using std::ranges::uninitialized_default_construct;
using std::ranges::uninitialized_default_construct_n;
using std::ranges::uninitialized_fill;
using std::ranges::uninitialized_fill_n;
using std::ranges::uninitialized_move;
using std::ranges::uninitialized_move_n;
using std::ranges::uninitialized_move_n_result;
using std::ranges::uninitialized_move_result;
using std::ranges::uninitialized_value_construct;
using std::ranges::uninitialized_value_construct_n;
} // namespace ranges
} // namespace vibes
