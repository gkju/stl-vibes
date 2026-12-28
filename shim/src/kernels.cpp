// A program may also use the library itself, with other flags. Rename the
// namespace so the linker cannot swap one copy's functions for the other's.
#define vibes vibes_shim_kernels
#include "../../include/vibes/algorithm.hpp"
#include "../../include/vibes/numeric.hpp"
#include "../../include/vibes/sort.hpp"
#undef vibes

#include "kernels.hpp"

#if !VIBES_AVX512 || !defined(__AVX512VBMI2__)
#error "The kernels need AVX-512 with VBMI2"
#endif

// Definitions for include/vibes_shim/config.hpp. They call the kernels directly,
// since the public functions would bring standard library code built for AVX-512
// into the program.
namespace vibes_shim __attribute__((visibility("hidden"))) {
namespace {

namespace kernel = vibes_shim_kernels::detail;

inline void note(call c, std::size_t n) {
    if (mode == 2) add_call(c, n);
}

template<class T>
bool has_nan(const T* p, std::size_t n) {
    const auto unordered = [](__m512i v) -> kernel::bits {
        if constexpr (std::same_as<T, float>)
            return _mm512_cmp_ps_mask(_mm512_castsi512_ps(v), _mm512_castsi512_ps(v), _CMP_UNORD_Q);
        else return _mm512_cmp_pd_mask(_mm512_castsi512_pd(v), _mm512_castsi512_pd(v), _CMP_UNORD_Q);
    };
    return kernel::first_match<false>(p, n, [=](__m512i v, std::size_t) { return unordered(v); }) != n;
}

} // namespace

// NaN breaks the ordering precondition of std::sort, but programs get away with
// it there. The vectorised sort could lose elements, so leave those inputs alone.
template<class T>
bool sort(T* p, std::size_t n, bool down) {
    if constexpr (std::is_floating_point_v<T>)
        if (has_nan(p, n)) return false;
    note(call::sort, n);
    if (down) kernel::sorting::vector_sort<kernel::sorting::order<T, true>>(p, n);
    else kernel::sorting::vector_sort<kernel::sorting::order<T, false>>(p, n);
    return true;
}

template<class T>
std::size_t find(const T* p, std::size_t n, T value) {
    note(call::find, n);
    return kernel::scan<false>(p, n, vibes_shim_kernels::equal_to<T>{value});
}

template<class T>
std::size_t count(const T* p, std::size_t n, T value) {
    note(call::count, n);
    return kernel::count_matches(p, n, vibes_shim_kernels::equal_to<T>{value});
}

template<class T>
std::size_t mismatch(const T* p, const T* q, std::size_t n) {
    note(call::mismatch, n);
    return kernel::compare_ranges<true>(p, q, n);
}

template<class T>
std::size_t adjacent_find(const T* p, std::size_t n) {
    note(call::adjacent_find, n);
    const auto i = kernel::compare_ranges<false>(p, p + 1, n - 1);
    return i == n - 1 ? n : i;
}

template<class T>
std::size_t min_element(const T* p, std::size_t n) {
    note(call::min_element, n);
    return kernel::extreme_index<false>(p, n);
}

template<class T>
std::size_t max_element(const T* p, std::size_t n) {
    note(call::max_element, n);
    return kernel::extreme_index<true>(p, n);
}

template<class T>
std::size_t last_max_element(const T* p, std::size_t n) {
    note(call::max_element, n);
    return kernel::last_equal(p, n, p[kernel::extreme_index<true>(p, n)]);
}

// Like the standard versions, remove and unique first look for something to do.
// Often there is nothing, and compressing every block would cost more than their
// loops.
template<class T>
std::size_t remove(T* p, std::size_t n, T value) {
    note(call::remove, n);
    const vibes_shim_kernels::equal_to<T> pred{value};
    const auto i = kernel::scan<false>(p, n, pred);
    return i == n ? n : i + kernel::compact<true>(p + i, n - i, p + i, pred);
}

template<class T>
std::size_t remove_copy(const T* p, std::size_t n, T* out, T value) {
    note(call::remove_copy, n);
    return kernel::compact<true>(p, n, out, vibes_shim_kernels::equal_to<T>{value});
}

template<class T>
std::size_t unique(T* p, std::size_t n) {
    note(call::unique, n);
    const auto i = kernel::compare_ranges<false>(p, p + 1, n - 1);
    return i == n - 1 ? n : i + kernel::unique_values(p + i, n - i, p + i);
}

template<class T>
std::size_t unique_copy(const T* p, std::size_t n, T* out) {
    note(call::unique_copy, n);
    return kernel::unique_values(p, n, out);
}

template<class T>
void replace(T* p, std::size_t n, T before, T after) {
    note(call::replace, n);
    kernel::replace_matches(p, n, vibes_shim_kernels::equal_to<T>{before}, after);
}

template<class T>
unsigned sum_32(const T* p, std::size_t n) {
    note(call::accumulate, n);
    return kernel::accumulate_integer(p, n, 0u);
}

template<class T>
unsigned long long sum_64(const T* p, std::size_t n) {
    note(call::accumulate, n);
    return kernel::accumulate_integer(p, n, 0ull);
}

#define SCANS(T) \
    template std::size_t find<T>(const T*, std::size_t, T); \
    template std::size_t count<T>(const T*, std::size_t, T); \
    template std::size_t mismatch<T>(const T*, const T*, std::size_t); \
    template std::size_t adjacent_find<T>(const T*, std::size_t); \
    template std::size_t min_element<T>(const T*, std::size_t); \
    template std::size_t max_element<T>(const T*, std::size_t); \
    template std::size_t last_max_element<T>(const T*, std::size_t); \
    template std::size_t remove<T>(T*, std::size_t, T); \
    template std::size_t remove_copy<T>(const T*, std::size_t, T*, T); \
    template std::size_t unique<T>(T*, std::size_t); \
    template std::size_t unique_copy<T>(const T*, std::size_t, T*); \
    template void replace<T>(T*, std::size_t, T, T); \
    template unsigned long long sum_64<T>(const T*, std::size_t);
#define SUM_32(T) template unsigned sum_32<T>(const T*, std::size_t);
#define SORT(T) template bool sort<T>(T*, std::size_t, bool);

SCANS(char) SCANS(signed char) SCANS(unsigned char)
SCANS(short) SCANS(unsigned short) SCANS(int) SCANS(unsigned)
SCANS(long) SCANS(unsigned long) SCANS(long long) SCANS(unsigned long long)
SUM_32(char) SUM_32(signed char) SUM_32(unsigned char)
SUM_32(short) SUM_32(unsigned short) SUM_32(int) SUM_32(unsigned)
SORT(short) SORT(unsigned short) SORT(int) SORT(unsigned)
SORT(long) SORT(unsigned long) SORT(long long) SORT(unsigned long long)
SORT(float) SORT(double)

} // namespace vibes_shim
