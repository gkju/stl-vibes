#pragma once

#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

// Which elements can't use the container that they are in.
namespace vibes::detail {

// Whether allocating runs no code of the user's, which could change the same container.
template<class A> inline constexpr bool std_allocator = false;
template<class T> inline constexpr bool std_allocator<std::allocator<T>> = true;

// Types that run no code of the user's when they are made from each other, copied or
// destroyed. Other elements could use the container they are in while that happens.
template<class T> inline constexpr bool quiet = std::is_scalar_v<T>;
template<class T> inline constexpr bool quiet<const T> = quiet<T>;
template<class T> inline constexpr bool quiet<T&> = quiet<T>;
template<class T> inline constexpr bool quiet<T&&> = quiet<T>;
template<class T, std::size_t N> inline constexpr bool quiet<T[N]> = quiet<T>;
template<class T, std::size_t N> inline constexpr bool quiet<const T[N]> = quiet<T>;
template<class C> inline constexpr bool quiet<std::basic_string<C>> = true;
template<class C> inline constexpr bool quiet<std::basic_string_view<C>> = true;
template<class T> inline constexpr bool quiet<std::vector<T>> = quiet<T>;
template<class A, class B> inline constexpr bool quiet<std::pair<A, B>> = quiet<A> && quiet<B>;
template<class... T> inline constexpr bool quiet<std::tuple<T...>> = (quiet<T> && ...);
template<> inline constexpr bool quiet<std::piecewise_construct_t> = true;

// Types that keep their memory when another value is assigned. Pairs are left out: with a reference
// in it, an assignment would write to something else.
template<class T> inline constexpr bool keeps_memory = false;
template<class C> inline constexpr bool keeps_memory<std::basic_string<C>> = true;
template<class T> inline constexpr bool keeps_memory<std::vector<T>> = quiet<T>;

} // namespace vibes::detail
