#pragma once

#include <algorithm>
#include <iterator>
#include <memory>
#include <utility>

// Plain C++ baselines for the benchmark's contiguous integer inputs. Leave
// vector width, unrolling, instruction selection and tail handling to the compiler.
namespace loop {

// Give the auto-vectoriser a pointer induction variable, even when the caller
// uses a standard-library iterator wrapper.
template<class I, class T>
T accumulate(I first, I last, T init) {
    const auto end = std::to_address(last);
    for (auto p = std::to_address(first); p != end; ++p) init += *p;
    return init;
}

template<class I, class T>
I find(I first, I last, T value) {
    for (; first != last; ++first)
        if (*first == value) break;
    return first;
}

template<class I, class P>
auto count_if(I first, I last, P pred) {
    std::iter_difference_t<I> n = 0;
    for (; first != last; ++first) n += pred(*first);
    return n;
}

template<class I, class T>
auto count(I first, I last, T value) {
    return loop::count_if(first, last, [value](auto x) { return x == value; });
}

template<class I>
auto mismatch(I first, I last, I other) {
    for (; first != last; ++first, ++other)
        if (*first != *other) break;
    return std::pair{first, other};
}

template<class I>
bool equal(I first, I last, I other) {
    bool same = true;
    for (; first != last; ++first, ++other) same &= (*first == *other);
    return same;
}

template<class I>
I adjacent_find(I first, I last) {
    if (first == last) return last;
    for (auto next = first + 1; next != last; ++first, ++next)
        if (*first == *next) return first;
    return last;
}

// Separate value reduction from index recovery so the compiler can vectorise
// the reduction while preserving the requested first/last tie behaviour.
template<class I>
I min_element(I first, I last) {
    if (first == last) return last;
    auto lo = *first;
    for (auto i = first + 1; i != last; ++i) lo = std::min(lo, *i);
    return loop::find(first, last, lo);
}

template<class I>
I max_element(I first, I last) {
    if (first == last) return last;
    auto hi = *first;
    for (auto i = first + 1; i != last; ++i) hi = std::max(hi, *i);
    return loop::find(first, last, hi);
}

template<class I>
auto minmax_element(I first, I last) {
    if (first == last) return std::pair{last, last};
    auto lo = *first, hi = *first;
    for (auto i = first + 1; i != last; ++i) {
        lo = std::min(lo, *i);
        hi = std::max(hi, *i);
    }
    auto right = last;
    while (*--right != hi) {}
    return std::pair{loop::find(first, last, lo), right};
}

template<class I, class O, class P>
O copy_if(I first, I last, O out, P pred) {
    for (; first != last; ++first)
        if (pred(*first)) *out++ = *first;
    return out;
}

template<class I, class O, class T>
O remove_copy(I first, I last, O out, T value) {
    return loop::copy_if(first, last, out, [value](auto x) { return x != value; });
}

template<class I, class O>
O unique_copy(I first, I last, O out) {
    if (first == last) return out;
    *out++ = *first;
    for (++first; first != last; ++first)
        if (*first != first[-1]) *out++ = *first;
    return out;
}

} // namespace loop
