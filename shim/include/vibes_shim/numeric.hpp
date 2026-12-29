#ifndef VIBES_SHIM_NUMERIC_HPP
#define VIBES_SHIM_NUMERIC_HPP
#pragma GCC system_header

#include "config.hpp"

namespace vibes_shim __attribute__((visibility("hidden"))) {

constexpr std::ptrdiff_t min_accumulate = 128;

// The kernels wrap around. That agrees with every sum that does not overflow,
// including one that is cut down to a narrow U after each step.
template<class _Tp, class _Up>
enable<(sizeof(_Tp) <= 4 && sizeof(_Up) <= 4), _Up> accumulate(const _Tp* __p, std::ptrdiff_t __n, _Up __init) {
    return static_cast<_Up>(static_cast<unsigned>(__init) + sum_32(__p, static_cast<std::size_t>(__n)));
}
template<class _Tp, class _Up>
enable<(sizeof(_Tp) > 4 || sizeof(_Up) > 4), _Up> accumulate(const _Tp* __p, std::ptrdiff_t __n, _Up __init) {
    return static_cast<_Up>(static_cast<unsigned long long>(__init) + sum_64(__p, static_cast<std::size_t>(__n)));
}

template<class _Tp, class _Up>
struct can_add : std::integral_constant<bool, is_integer<plain<_Tp>>::value && is_integer<_Up>::value> {};

template<class _Fp, class _Up> struct is_plus : std::false_type {};
template<class _Up> struct is_plus<std::plus<_Up>, _Up> : std::true_type {};
template<class _Up> struct is_plus<std::plus<void>, _Up> : std::true_type {};

} // namespace vibes_shim

#define VIBES_SHIM_PARAMS class _Tp
#define VIBES_SHIM_ITERATOR _Tp*
#include "numeric.inc"
#undef VIBES_SHIM_PARAMS
#undef VIBES_SHIM_ITERATOR

#define VIBES_SHIM_PARAMS class _Tp, class _Cp
#define VIBES_SHIM_ITERATOR __gnu_cxx::__normal_iterator<_Tp*, _Cp>
#include "numeric.inc"
#undef VIBES_SHIM_PARAMS
#undef VIBES_SHIM_ITERATOR

#endif
