#pragma once

#include <concepts>
#include <cstddef>
#include <iterator>
#include <memory>
#include <ranges>
#include <tuple>
#include <type_traits>
#include <utility>
#if __has_include(<version>)
#include <version>
#endif

// What the constructors and deduction guides of all sets and maps share.

// Containers from ranges, with std::from_range and insert_range().
#if __cplusplus > 202002L && defined(__cpp_lib_containers_ranges)
#define VIBES_CPP23_RANGES 1
#else
#define VIBES_CPP23_RANGES 0
#endif

namespace vibes::detail {

template<class R, class T>
concept elements_of = std::ranges::input_range<R> && std::convertible_to<std::ranges::range_reference_t<R>, T>;

namespace guides {
// Which kind of argument a deduction guide has, in the standard's words.
template<class A>
concept allocator = requires(A& a) { typename A::value_type; a.allocate(std::size_t{}); };
template<class C>
concept not_allocator = !allocator<C>;
template<class H>
concept hash = !allocator<H> && !std::is_integral_v<H>;
template<class I>
concept iterator = std::convertible_to<typename std::iterator_traits<I>::iterator_category, std::input_iterator_tag> &&
                   !std::is_void_v<typename std::iterator_traits<I>::value_type>;

template<class I> using element_t = typename std::iterator_traits<I>::value_type;
template<class V> using key_t = std::remove_const_t<std::tuple_element_t<0, V>>; // Of a pair, or a tuple with two elements.
template<class V> using mapped_t = std::tuple_element_t<1, V>;
template<class V> using pair_t = std::pair<const key_t<V>, mapped_t<V>>;
template<class I> using key_of = key_t<element_t<I>>;
template<class I> using mapped_of = mapped_t<element_t<I>>;
template<class I> using pair_of = pair_t<element_t<I>>;
template<class R> using range_key = key_t<std::ranges::range_value_t<R>>;
template<class R> using range_mapped = mapped_t<std::ranges::range_value_t<R>>;
template<class R> using range_pair = pair_t<std::ranges::range_value_t<R>>;
} // namespace guides
} // namespace vibes::detail
