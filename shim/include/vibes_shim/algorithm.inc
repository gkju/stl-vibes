// Overloads on one range, for one iterator form. See algorithm.hpp.
namespace std {

template<VIBES_SHIM_PARAMS,
         vibes_shim::enable<vibes_shim::can_sort<_Tp>::value, int> = 0>
_GLIBCXX20_CONSTEXPR void
sort(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_sort) &&
        vibes_shim::sort_range(vibes_shim::raw(__first), vibes_shim::raw(__last), false)) return;
    std::sort<VIBES_SHIM_ITERATOR>(__first, __last);
}

template<VIBES_SHIM_PARAMS, class _Fp,
         vibes_shim::enable<vibes_shim::can_sort<_Tp>::value && vibes_shim::order<_Fp, _Tp>::value != 0, int> = 0>
_GLIBCXX20_CONSTEXPR void
sort(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, _Fp __comp) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_sort) &&
        vibes_shim::sort_range(vibes_shim::raw(__first), vibes_shim::raw(__last),
                               vibes_shim::order<_Fp, _Tp>::value < 0)) return;
    std::sort<VIBES_SHIM_ITERATOR, _Fp>(__first, __last, __comp);
}

// Sorting backwards is sorting the underlying range the other way round.
template<VIBES_SHIM_PARAMS,
         vibes_shim::enable<vibes_shim::can_sort<_Tp>::value, int> = 0>
_GLIBCXX20_CONSTEXPR void
sort(reverse_iterator<VIBES_SHIM_ITERATOR> __first, reverse_iterator<VIBES_SHIM_ITERATOR> __last) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_sort) &&
        vibes_shim::sort_range(vibes_shim::raw(__last.base()), vibes_shim::raw(__first.base()), true)) return;
    std::sort<reverse_iterator<VIBES_SHIM_ITERATOR>>(__first, __last);
}

template<VIBES_SHIM_PARAMS,
         vibes_shim::enable<vibes_shim::can_stable_sort<_Tp>::value, int> = 0>
VIBES_SHIM_CONSTEXPR_26 void
stable_sort(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_sort) &&
        vibes_shim::sort_range(vibes_shim::raw(__first), vibes_shim::raw(__last), false)) return;
    std::stable_sort<VIBES_SHIM_ITERATOR>(__first, __last);
}

template<VIBES_SHIM_PARAMS, class _Fp,
         vibes_shim::enable<vibes_shim::can_stable_sort<_Tp>::value &&
                            vibes_shim::order<_Fp, _Tp>::value != 0, int> = 0>
VIBES_SHIM_CONSTEXPR_26 void
stable_sort(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, _Fp __comp) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_sort) &&
        vibes_shim::sort_range(vibes_shim::raw(__first), vibes_shim::raw(__last),
                               vibes_shim::order<_Fp, _Tp>::value < 0)) return;
    std::stable_sort<VIBES_SHIM_ITERATOR, _Fp>(__first, __last, __comp);
}

template<VIBES_SHIM_PARAMS, class _Up,
         vibes_shim::enable<vibes_shim::can_find<_Tp, _Up>::value, int> = 0>
_GLIBCXX_NODISCARD _GLIBCXX20_CONSTEXPR VIBES_SHIM_ITERATOR
find(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, const _Up& __value) {
    using _Vp = vibes_shim::plain<_Tp>;
    if (vibes_shim::use(__last - __first, vibes_shim::min_scan) && vibes_shim::representable<_Vp>(__value))
        return __first + vibes_shim::find_index<_Vp>(
            vibes_shim::raw(__first), __last - __first, static_cast<_Vp>(__value));
    return std::find<VIBES_SHIM_ITERATOR, _Up>(__first, __last, __value);
}

template<VIBES_SHIM_PARAMS, class _Up,
         vibes_shim::enable<vibes_shim::can_match<_Tp, _Up>::value, int> = 0>
_GLIBCXX_NODISCARD _GLIBCXX20_CONSTEXPR ptrdiff_t
count(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, const _Up& __value) {
    using _Vp = vibes_shim::plain<_Tp>;
    if (vibes_shim::use(__last - __first, vibes_shim::min_pass) && vibes_shim::representable<_Vp>(__value))
        return static_cast<ptrdiff_t>(vibes_shim::count<_Vp>(
            vibes_shim::raw(__first), static_cast<size_t>(__last - __first), static_cast<_Vp>(__value)));
    return std::count<VIBES_SHIM_ITERATOR, _Up>(__first, __last, __value);
}

template<VIBES_SHIM_PARAMS,
         vibes_shim::enable<vibes_shim::can_scan<_Tp>::value, int> = 0>
_GLIBCXX_NODISCARD _GLIBCXX20_CONSTEXPR VIBES_SHIM_ITERATOR
adjacent_find(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last) {
    using _Vp = vibes_shim::plain<_Tp>;
    if (vibes_shim::use(__last - __first, vibes_shim::min_scan + 1))
        return __first + vibes_shim::adjacent_index<_Vp>(vibes_shim::raw(__first), __last - __first);
    return std::adjacent_find<VIBES_SHIM_ITERATOR>(__first, __last);
}

template<VIBES_SHIM_PARAMS,
         vibes_shim::enable<vibes_shim::can_scan<_Tp>::value, int> = 0>
_GLIBCXX_NODISCARD _GLIBCXX14_CONSTEXPR VIBES_SHIM_ITERATOR
min_element(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last) {
    using _Vp = vibes_shim::plain<_Tp>;
    if (vibes_shim::use(__last - __first, vibes_shim::min_pass))
        return __first + static_cast<ptrdiff_t>(
            vibes_shim::min_element<_Vp>(vibes_shim::raw(__first), static_cast<size_t>(__last - __first)));
    return std::min_element<VIBES_SHIM_ITERATOR>(__first, __last);
}

template<VIBES_SHIM_PARAMS,
         vibes_shim::enable<vibes_shim::can_scan<_Tp>::value, int> = 0>
_GLIBCXX_NODISCARD _GLIBCXX14_CONSTEXPR VIBES_SHIM_ITERATOR
max_element(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last) {
    using _Vp = vibes_shim::plain<_Tp>;
    if (vibes_shim::use(__last - __first, vibes_shim::min_pass))
        return __first + static_cast<ptrdiff_t>(
            vibes_shim::max_element<_Vp>(vibes_shim::raw(__first), static_cast<size_t>(__last - __first)));
    return std::max_element<VIBES_SHIM_ITERATOR>(__first, __last);
}

template<VIBES_SHIM_PARAMS,
         vibes_shim::enable<vibes_shim::can_scan<_Tp>::value, int> = 0>
_GLIBCXX_NODISCARD _GLIBCXX14_CONSTEXPR pair<VIBES_SHIM_ITERATOR, VIBES_SHIM_ITERATOR>
minmax_element(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last) {
    using _Vp = vibes_shim::plain<_Tp>;
    using _Ip = VIBES_SHIM_ITERATOR;
    if (vibes_shim::use(__last - __first, vibes_shim::min_pass)) {
        const _Vp* __p = vibes_shim::raw(__first);
        const auto __n = static_cast<size_t>(__last - __first);
        return pair<_Ip, _Ip>(__first + static_cast<ptrdiff_t>(vibes_shim::min_element<_Vp>(__p, __n)),
                          __first + static_cast<ptrdiff_t>(vibes_shim::last_max_element<_Vp>(__p, __n)));
    }
    return std::minmax_element<_Ip>(__first, __last);
}

template<VIBES_SHIM_PARAMS, class _Up,
         vibes_shim::enable<vibes_shim::can_match<_Tp, _Up>::value && !is_const<_Tp>::value, int> = 0>
_GLIBCXX_NODISCARD _GLIBCXX20_CONSTEXPR VIBES_SHIM_ITERATOR
remove(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, const _Up& __value) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_pass) && vibes_shim::representable<_Tp>(__value) &&
        !vibes_shim::aliases<_Tp>(__value, vibes_shim::raw(__first), __last - __first))
        return __first + static_cast<ptrdiff_t>(vibes_shim::remove<_Tp>(
            vibes_shim::raw(__first), static_cast<size_t>(__last - __first), static_cast<_Tp>(__value)));
    return std::remove<VIBES_SHIM_ITERATOR, _Up>(__first, __last, __value);
}

template<VIBES_SHIM_PARAMS,
         vibes_shim::enable<vibes_shim::can_scan<_Tp>::value && !is_const<_Tp>::value, int> = 0>
_GLIBCXX_NODISCARD _GLIBCXX20_CONSTEXPR VIBES_SHIM_ITERATOR
unique(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_scan + 1))
        return __first + static_cast<ptrdiff_t>(
            vibes_shim::unique<_Tp>(vibes_shim::raw(__first), static_cast<size_t>(__last - __first)));
    return std::unique<VIBES_SHIM_ITERATOR>(__first, __last);
}

template<VIBES_SHIM_PARAMS, class _Up,
         vibes_shim::enable<vibes_shim::can_match<_Tp, _Up>::value && !is_const<_Tp>::value, int> = 0>
_GLIBCXX20_CONSTEXPR void
replace(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, const _Up& __before, const _Up& __after) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_pass) && vibes_shim::representable<_Tp>(__before) &&
        !vibes_shim::aliases<_Tp>(__before, vibes_shim::raw(__first), __last - __first) &&
        !vibes_shim::aliases<_Tp>(__after, vibes_shim::raw(__first), __last - __first))
        return vibes_shim::replace<_Tp>(vibes_shim::raw(__first), static_cast<size_t>(__last - __first),
                                      static_cast<_Tp>(__before), static_cast<_Tp>(__after));
    std::replace<VIBES_SHIM_ITERATOR, _Up>(__first, __last, __before, __after);
}

} // namespace std
