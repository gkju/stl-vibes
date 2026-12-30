#pragma once

#include <cstddef>

namespace vibes::detail {

// Where the answer of a binary search is: in the size elements from the element at on.
struct partition {
    std::size_t at, size;
};

// The first steps of a search without branches, down to two cache lines. If a step compares with
// one element, the next can't load anything before it is there, which is slow if the array isn't
// in the cache. Comparing with three loads them side by side and leaves a quarter, so there are
// half as many waits. In the cache it is no slower. Not inlined, to keep short searches short.
template<class T, class F>
#if defined(__GNUC__)
[[gnu::noinline]]
#endif
partition quarter(const T* a, std::size_t n, F before) noexcept {
    std::size_t lo = 0;
    while (n > 128 / sizeof(T)) {
        const std::size_t part = n / 4;
        const T* p = a + lo + part - 1;
        // The elements before the key come first, so their number says which part it is.
        std::size_t parts = before(p[0]);
        parts += before(p[part]);
        parts += before(p[2 * part]);
        lo += parts * part;
        n -= 3 * part;
    }
    return {lo, n};
}

} // namespace vibes::detail
