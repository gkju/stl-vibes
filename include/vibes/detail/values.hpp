// Copies of elements, for code that was written for std::map.
#pragma once

#include <iterator>
#include <type_traits>
#include <utility>

// Whether a pair of references has a common reference with a pair of values, as from C++23. libc++ had
// that long before it had all of std::views::zip, which the macro stands for.
#if defined(__cpp_lib_ranges_zip) || (defined(_LIBCPP_VERSION) && __cplusplus > 202002L)
#define VIBES_COMMON_PAIRS 1
#else
#define VIBES_COMMON_PAIRS 0
#endif

namespace vibes {

namespace detail::hashing {
template<class Key, class Mapped>
struct seen_pair;
}

// What `auto x = *it` gives with std::map: a copy of the element. The iterators of fastmap
// and fast_unordered_map return a pair of references, so there `auto x = *it` still refers to
// the map.
template<class T>
constexpr std::decay_t<T> value_of(T&& x) { return std::forward<T>(x); }
template<class K, class V>
constexpr std::pair<const K, std::remove_cv_t<V>> value_of(std::pair<const K&, V&>&& x) { return {x.first, x.second}; }
template<class K, class V>
constexpr std::pair<const K, std::remove_cv_t<V>> value_of(detail::hashing::seen_pair<K, V>&& x) { return {x.first, x.second}; }

namespace detail {

template<class R>
class values {
    R range_; // A reference, or the range itself if it was a temporary.

public:
    template<class I>
    struct iterator {
        I at;
        constexpr decltype(auto) operator*() const { return value_of(*at); }
        constexpr iterator& operator++() { ++at; return *this; }
        template<class E>
        constexpr bool operator!=(const E& end) const { return at != end; }
    };

    constexpr explicit values(R&& r) : range_(std::forward<R>(r)) {}
    constexpr auto begin() {
        using std::begin;
        return iterator<decltype(begin(range_))>{begin(range_)};
    }
    constexpr auto end() {
        using std::end;
        return end(range_);
    }
};

} // namespace detail

// for (auto [key, value] : values_of(map)) copies each element, as with std::map.
template<class R>
constexpr detail::values<R> values_of(R&& range) { return detail::values<R>(std::forward<R>(range)); }

} // namespace vibes
