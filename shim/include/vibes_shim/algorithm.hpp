#ifndef VIBES_SHIM_ALGORITHM_HPP
#define VIBES_SHIM_ALGORITHM_HPP
#pragma GCC system_header

#include "config.hpp"

#include <utility>

namespace vibes_shim __attribute__((visibility("hidden"))) {

// Shorter ranges go to the standard library, where a call would cost more than
// it saves. In elements, measured with bench/shim.cpp.
constexpr std::ptrdiff_t min_sort = 96;
constexpr std::ptrdiff_t min_scan = 96;
constexpr std::ptrdiff_t min_pass = 64;

// A search often ends within a few elements. Look at those before the call.
constexpr std::size_t probe = 16;

template<class _Tp>
struct can_scan : is_integer<plain<_Tp>> {};

template<class _Tp, class _Up>
struct can_match : std::integral_constant<bool, can_scan<_Tp>::value && std::is_integral<_Up>::value &&
                                                !std::is_volatile<_Up>::value> {};
// libstdc++ already searches bytes with memchr.
template<class _Tp, class _Up>
struct can_find : std::integral_constant<bool, can_match<_Tp, _Up>::value && sizeof(_Tp) != 1> {};

template<class _Tp, class _Up>
struct can_pair : std::integral_constant<bool, can_scan<_Tp>::value &&
                                               std::is_same<plain<_Tp>, plain<_Up>>::value> {};

template<class _Tp>
struct can_sort : std::integral_constant<bool, (is_integer<_Tp>::value && sizeof(_Tp) >= 2) ||
                                               std::is_same<_Tp, float>::value ||
                                               std::is_same<_Tp, double>::value> {};
// Equal integers cannot be told apart, so any sort of them is stable. Zeros of
// different sign can.
template<class _Tp>
struct can_stable_sort : std::integral_constant<bool, is_integer<_Tp>::value && sizeof(_Tp) >= 2> {};

// 1 for ascending, -1 for descending, 0 for an order we do not know.
template<class _Fp, class _Tp> struct order : std::integral_constant<int, 0> {};
template<class _Tp> struct order<std::less<_Tp>, _Tp> : std::integral_constant<int, 1> {};
template<class _Tp> struct order<std::less<void>, _Tp> : std::integral_constant<int, 1> {};
template<class _Tp> struct order<std::greater<_Tp>, _Tp> : std::integral_constant<int, -1> {};
template<class _Tp> struct order<std::greater<void>, _Tp> : std::integral_constant<int, -1> {};

// An element x matches when x == value after the usual conversions, which keep
// distinct elements distinct. So at most one element value matches, if any.
template<class _Tp, class _Up>
bool representable(const _Up& __value) {
    using __common = typename std::common_type<_Tp, _Up>::type;
    return static_cast<__common>(static_cast<_Tp>(__value)) == static_cast<__common>(__value);
}

// Whether writing to p[0, n) could change 'value' while it is still in use.
template<class _Tp, class _Up>
bool aliases(const _Up& __value, const _Tp* __p, std::ptrdiff_t __n) {
    const auto __at = reinterpret_cast<__UINTPTR_TYPE__>(std::addressof(__value));
    const auto __from = reinterpret_cast<__UINTPTR_TYPE__>(__p);
    return __at + sizeof(_Up) > __from && __at < __from + static_cast<std::size_t>(__n) * sizeof(_Tp);
}

template<class _Tp>
bool sort_range(_Tp* __first, _Tp* __last, bool __down) {
    return sort(__first, static_cast<std::size_t>(__last - __first), __down);
}

template<class _Tp>
std::ptrdiff_t find_index(const _Tp* __p, std::ptrdiff_t __n, _Tp __value) {
    for (std::size_t __i = 0; __i < probe; ++__i)
        if (__p[__i] == __value) return static_cast<std::ptrdiff_t>(__i);
    return static_cast<std::ptrdiff_t>(probe + find(__p + probe, static_cast<std::size_t>(__n) - probe, __value));
}

template<class _Tp>
std::ptrdiff_t mismatch_index(const _Tp* __p, const _Tp* __q, std::ptrdiff_t __n) {
    for (std::size_t __i = 0; __i < probe; ++__i)
        if (__p[__i] != __q[__i]) return static_cast<std::ptrdiff_t>(__i);
    return static_cast<std::ptrdiff_t>(
        probe + mismatch(__p + probe, __q + probe, static_cast<std::size_t>(__n) - probe));
}

template<class _Tp>
std::ptrdiff_t adjacent_index(const _Tp* __p, std::ptrdiff_t __n) {
    for (std::size_t __i = 0; __i < probe; ++__i)
        if (__p[__i] == __p[__i + 1]) return static_cast<std::ptrdiff_t>(__i);
    return static_cast<std::ptrdiff_t>(probe + adjacent_find(__p + probe, static_cast<std::size_t>(__n) - probe));
}

} // namespace vibes_shim

#ifdef _GLIBCXX26_CONSTEXPR
#define VIBES_SHIM_CONSTEXPR_26 _GLIBCXX26_CONSTEXPR
#else
#define VIBES_SHIM_CONSTEXPR_26
#endif

// Overload resolution prefers a template on T* or on a vector's iterator over the
// standard one on any iterator. These forms cover pointers, std::array, vector,
// string and span. The standard templates stay reachable by naming the iterator
// as an explicit template argument, which none of ours accept.
#define VIBES_SHIM_PARAMS class _Tp
#define VIBES_SHIM_ITERATOR _Tp*
#include "algorithm.inc"
#define VIBES_SHIM_PARAMS_2 class _Up
#define VIBES_SHIM_ITERATOR_2 _Up*
#include "algorithm_2.inc"
#undef VIBES_SHIM_PARAMS_2
#undef VIBES_SHIM_ITERATOR_2
#define VIBES_SHIM_PARAMS_2 class _Up, class _Dp
#define VIBES_SHIM_ITERATOR_2 __gnu_cxx::__normal_iterator<_Up*, _Dp>
#include "algorithm_2.inc"
#undef VIBES_SHIM_PARAMS_2
#undef VIBES_SHIM_ITERATOR_2
#undef VIBES_SHIM_PARAMS
#undef VIBES_SHIM_ITERATOR

#define VIBES_SHIM_PARAMS class _Tp, class _Cp
#define VIBES_SHIM_ITERATOR __gnu_cxx::__normal_iterator<_Tp*, _Cp>
#include "algorithm.inc"
#define VIBES_SHIM_PARAMS_2 class _Up
#define VIBES_SHIM_ITERATOR_2 _Up*
#include "algorithm_2.inc"
#undef VIBES_SHIM_PARAMS_2
#undef VIBES_SHIM_ITERATOR_2
#define VIBES_SHIM_PARAMS_2 class _Up, class _Dp
#define VIBES_SHIM_ITERATOR_2 __gnu_cxx::__normal_iterator<_Up*, _Dp>
#include "algorithm_2.inc"
#undef VIBES_SHIM_PARAMS_2
#undef VIBES_SHIM_ITERATOR_2
#undef VIBES_SHIM_PARAMS
#undef VIBES_SHIM_ITERATOR

#undef VIBES_SHIM_CONSTEXPR_26

#endif
