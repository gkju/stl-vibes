// Overloads on two ranges, for one pair of iterator forms. See algorithm.hpp.
namespace std {

template<VIBES_SHIM_PARAMS, VIBES_SHIM_PARAMS_2,
         vibes_shim::enable<vibes_shim::can_pair<_Tp, _Up>::value, int> = 0>
_GLIBCXX_NODISCARD _GLIBCXX20_CONSTEXPR pair<VIBES_SHIM_ITERATOR, VIBES_SHIM_ITERATOR_2>
mismatch(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, VIBES_SHIM_ITERATOR_2 __second) {
    using _Vp = vibes_shim::plain<_Tp>;
    using _Ip = VIBES_SHIM_ITERATOR;
    using _Jp = VIBES_SHIM_ITERATOR_2;
    if (vibes_shim::use(__last - __first, vibes_shim::min_scan)) {
        const auto __i = vibes_shim::mismatch_index<_Vp>(
            vibes_shim::raw(__first), vibes_shim::raw(__second), __last - __first);
        return pair<_Ip, _Jp>(__first + __i, __second + __i);
    }
    return std::mismatch<_Ip, _Jp>(__first, __last, __second);
}

#if __cplusplus >= 201402L
template<VIBES_SHIM_PARAMS, VIBES_SHIM_PARAMS_2,
         vibes_shim::enable<vibes_shim::can_pair<_Tp, _Up>::value, int> = 0>
_GLIBCXX_NODISCARD _GLIBCXX20_CONSTEXPR pair<VIBES_SHIM_ITERATOR, VIBES_SHIM_ITERATOR_2>
mismatch(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last,
         VIBES_SHIM_ITERATOR_2 __second, VIBES_SHIM_ITERATOR_2 __end) {
    using _Vp = vibes_shim::plain<_Tp>;
    using _Ip = VIBES_SHIM_ITERATOR;
    using _Jp = VIBES_SHIM_ITERATOR_2;
    const ptrdiff_t __n = __last - __first < __end - __second ? __last - __first : __end - __second;
    if (vibes_shim::use(__n, vibes_shim::min_scan)) {
        const auto __i = vibes_shim::mismatch_index<_Vp>(vibes_shim::raw(__first), vibes_shim::raw(__second), __n);
        return pair<_Ip, _Jp>(__first + __i, __second + __i);
    }
    return std::mismatch<_Ip, _Jp>(__first, __last, __second, __end);
}
#endif

template<VIBES_SHIM_PARAMS, VIBES_SHIM_PARAMS_2, class _Wp,
         vibes_shim::enable<vibes_shim::can_pair<_Tp, _Up>::value && vibes_shim::can_match<_Tp, _Wp>::value &&
                            !is_const<_Up>::value, int> = 0>
_GLIBCXX20_CONSTEXPR VIBES_SHIM_ITERATOR_2
remove_copy(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, VIBES_SHIM_ITERATOR_2 __out, const _Wp& __value) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_pass) && vibes_shim::representable<_Up>(__value) &&
        !vibes_shim::aliases<_Up>(__value, vibes_shim::raw(__out), __last - __first))
        return __out + static_cast<ptrdiff_t>(vibes_shim::remove_copy<_Up>(
            vibes_shim::raw(__first), static_cast<size_t>(__last - __first), vibes_shim::raw(__out),
            static_cast<_Up>(__value)));
    return std::remove_copy<VIBES_SHIM_ITERATOR, VIBES_SHIM_ITERATOR_2, _Wp>(__first, __last, __out, __value);
}

template<VIBES_SHIM_PARAMS, VIBES_SHIM_PARAMS_2,
         vibes_shim::enable<vibes_shim::can_pair<_Tp, _Up>::value && !is_const<_Up>::value, int> = 0>
_GLIBCXX20_CONSTEXPR VIBES_SHIM_ITERATOR_2
unique_copy(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, VIBES_SHIM_ITERATOR_2 __out) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_scan + 1))
        return __out + static_cast<ptrdiff_t>(vibes_shim::unique_copy<_Up>(
            vibes_shim::raw(__first), static_cast<size_t>(__last - __first), vibes_shim::raw(__out)));
    return std::unique_copy<VIBES_SHIM_ITERATOR, VIBES_SHIM_ITERATOR_2>(__first, __last, __out);
}

} // namespace std
