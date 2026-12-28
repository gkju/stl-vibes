// Overloads for one iterator form. See algorithm.hpp.
namespace std {

template<VIBES_SHIM_PARAMS, class _Up,
         vibes_shim::enable<vibes_shim::can_add<_Tp, _Up>::value, int> = 0>
_GLIBCXX20_CONSTEXPR _Up
accumulate(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, _Up __init) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_accumulate))
        return vibes_shim::accumulate(vibes_shim::raw(__first), __last - __first, __init);
    return std::accumulate<VIBES_SHIM_ITERATOR, _Up>(__first, __last, __init);
}

template<VIBES_SHIM_PARAMS, class _Up, class _Fp,
         vibes_shim::enable<vibes_shim::can_add<_Tp, _Up>::value && vibes_shim::is_plus<_Fp, _Up>::value, int> = 0>
_GLIBCXX20_CONSTEXPR _Up
accumulate(VIBES_SHIM_ITERATOR __first, VIBES_SHIM_ITERATOR __last, _Up __init, _Fp __op) {
    if (vibes_shim::use(__last - __first, vibes_shim::min_accumulate))
        return vibes_shim::accumulate(vibes_shim::raw(__first), __last - __first, __init);
    return std::accumulate<VIBES_SHIM_ITERATOR, _Up, _Fp>(__first, __last, __init, __op);
}

} // namespace std
