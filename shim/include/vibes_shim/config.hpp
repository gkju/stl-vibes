#ifndef VIBES_SHIM_CONFIG_HPP
#define VIBES_SHIM_CONFIG_HPP
#pragma GCC system_header

// The shim adds overloads next to libstdc++'s own. With any other library or
// target, or with a sanitizer that has to see every access, it adds nothing.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__) || defined(__SANITIZE_HWADDRESS__)
#define VIBES_SHIM_SANITIZED 1
#elif defined(__has_feature)
#if __has_feature(address_sanitizer) || __has_feature(memory_sanitizer) || \
    __has_feature(thread_sanitizer) || __has_feature(hwaddress_sanitizer)
#define VIBES_SHIM_SANITIZED 1
#endif
#endif

#if !defined(VIBES_SHIM_DISABLE) && !defined(VIBES_SHIM_SANITIZED) && defined(__GLIBCXX__) && \
    defined(__x86_64__) && defined(__LP64__) && __cplusplus >= 201103L && _GLIBCXX_RELEASE >= 10
#define VIBES_SHIM_ACTIVE 1
#else
#define VIBES_SHIM_ACTIVE 0
#endif

#if VIBES_SHIM_ACTIVE

#include <cstddef>
#include <functional>
#include <iterator>
#include <type_traits>

// Everything here has to compile as C++11, whatever the program uses.
namespace vibes_shim __attribute__((visibility("hidden"))) {

// 0 calls the standard library, 1 the kernels, 2 also counts calls. It is 0 until
// start-up code has checked the CPU, and stays 0 without the instructions needed.
extern int mode;

// Compiled separately, so the program keeps its own flags and language version.
// Each has instantiations for the types below and needs at least 64 bytes.
template<class _Tp> bool sort(_Tp* __p, std::size_t __n, bool __down); // false: has NaN, untouched
template<class _Tp> std::size_t find(const _Tp* __p, std::size_t __n, _Tp __value);
template<class _Tp> std::size_t count(const _Tp* __p, std::size_t __n, _Tp __value);
template<class _Tp> std::size_t mismatch(const _Tp* __p, const _Tp* __q, std::size_t __n);
template<class _Tp> std::size_t adjacent_find(const _Tp* __p, std::size_t __n);
template<class _Tp> std::size_t min_element(const _Tp* __p, std::size_t __n);
template<class _Tp> std::size_t max_element(const _Tp* __p, std::size_t __n);
template<class _Tp> std::size_t last_max_element(const _Tp* __p, std::size_t __n);
template<class _Tp> std::size_t remove(_Tp* __p, std::size_t __n, _Tp __value);
template<class _Tp> std::size_t remove_copy(const _Tp* __p, std::size_t __n, _Tp* __out, _Tp __value);
template<class _Tp> std::size_t unique(_Tp* __p, std::size_t __n);
template<class _Tp> std::size_t unique_copy(const _Tp* __p, std::size_t __n, _Tp* __out);
template<class _Tp> void replace(_Tp* __p, std::size_t __n, _Tp __before, _Tp __after);
// Sums modulo 2^32 and 2^64. The first takes elements of up to 32 bits.
template<class _Tp> unsigned sum_32(const _Tp* __p, std::size_t __n);
template<class _Tp> unsigned long long sum_64(const _Tp* __p, std::size_t __n);

template<class _Tp> struct is_integer : std::false_type {};
template<> struct is_integer<char> : std::true_type {};
template<> struct is_integer<signed char> : std::true_type {};
template<> struct is_integer<unsigned char> : std::true_type {};
template<> struct is_integer<short> : std::true_type {};
template<> struct is_integer<unsigned short> : std::true_type {};
template<> struct is_integer<int> : std::true_type {};
template<> struct is_integer<unsigned> : std::true_type {};
template<> struct is_integer<long> : std::true_type {};
template<> struct is_integer<unsigned long> : std::true_type {};
template<> struct is_integer<long long> : std::true_type {};
template<> struct is_integer<unsigned long long> : std::true_type {};

template<class _Tp> using plain = typename std::remove_const<_Tp>::type;

template<bool _Bp, class _Rp> using enable = typename std::enable_if<_Bp, _Rp>::type;

_GLIBCXX14_CONSTEXPR inline bool use(std::ptrdiff_t __n, std::ptrdiff_t __least) {
    return !__builtin_is_constant_evaluated() && __n >= __least && mode != 0;
}

template<class _Tp>
_Tp* raw(_Tp* __p) { return __p; }
template<class _Tp, class _Cp>
_Tp* raw(const __gnu_cxx::__normal_iterator<_Tp*, _Cp>& __i) { return __i.base(); }

} // namespace vibes_shim

#endif // VIBES_SHIM_ACTIVE
#endif
