#pragma once

#include <cstdlib>
#include <iostream>

#define CHECK(...) do { \
    if (!(__VA_ARGS__)) { \
        std::cerr << __FILE__ << ':' << __LINE__ << ": " #__VA_ARGS__ << '\n'; \
        std::abort(); \
    } \
} while (false)

// The answers of a plain loop, where a leading NaN wins and later ones never do.
template<class I, class C>
I plain_min(I first, I last, C comp) {
    I best = first;
    for (; first != last; ++first) if (comp(*first, *best)) best = first;
    return best;
}
template<class I, class C>
I plain_max(I first, I last, C comp) {
    I best = first;
    for (; first != last; ++first) if (comp(*best, *first)) best = first;
    return best;
}
