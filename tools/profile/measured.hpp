#pragma once
#include "candidates.hpp"

#include <vibes/distmap.hpp>
#include <vibes/distset.hpp>

namespace profile {
// The distributions of a trace that is read at run time. They act exactly like the ones
// with template arguments, which are only read when a container is rebuilt.
struct measured_uniform {};
struct measured_quantiles {};
struct measured_dense {};
template<class K> struct measured { static inline fit now; };
template<class K, int End, class Dist> struct measured_from {};
template<class K> using measured_split = vibes::dist::split<vibes::dist::uniform<>,
    measured_from<K, 0, vibes::dist::dense<>>, measured_from<K, 1, vibes::dist::uniform<>>>;
} // namespace profile

namespace vibes::detail {
template<> inline constexpr bool is_dense<profile::measured_dense> = true;
template<class Key, class Bits, class Code>
struct places_for<Key, Bits, Code, profile::measured_uniform> {
    using type = uniform_places<Key, Bits, Code>;
    static constexpr bool known = true;
    static inline std::size_t expected = 0;
    static void knots(Bits* to) noexcept {
        to[0] = static_cast<Bits>(profile::measured<Key>::now.lo);
        to[1] = static_cast<Bits>(profile::measured<Key>::now.hi);
    }
};
template<class Key, class Bits, class Code>
struct places_for<Key, Bits, Code, profile::measured_quantiles> {
    using type = quantile_places<Bits>;
    static constexpr bool known = true;
    static inline std::size_t expected = 0;
    static void knots(Bits* to) noexcept { for (int i = 0; i < 33; ++i) to[i] = static_cast<Bits>(profile::measured<Key>::now.knots[i]); }
};
template<class Key>
struct window_for<Key, profile::measured_dense> {
    struct type {
        static constexpr bool known = true;
        static inline Key lo{}, hi{};
    };
};
template<class K, int End, class Dist>
struct piece_of<profile::measured_from<K, End, Dist>> {
    using type = Dist;
    static inline K first{};
};
} // namespace vibes::detail

namespace profile {

// Before making a container with one of the measured distributions.
template<class K>
void use(const fit& f) {
    using code = vibes::detail::order_code<K>;
    using bits = typename code::bits;
    using up = vibes::detail::order_bits<K, std::less<K>>;
    measured<K>::now = f;
    vibes::detail::places_for<K, bits, up, measured_uniform>::expected = f.expected;
    vibes::detail::places_for<K, bits, up, measured_quantiles>::expected = f.expected;
    vibes::detail::window_for<K, measured_dense>::type::lo = code::from(static_cast<bits>(f.lo));
    vibes::detail::window_for<K, measured_dense>::type::hi = code::from(static_cast<bits>(f.hi));
    if constexpr (std::is_integral_v<K>) {
        vibes::detail::piece_of<measured_from<K, 0, vibes::dist::dense<>>>::first = code::from(static_cast<bits>(f.from));
        vibes::detail::piece_of<measured_from<K, 1, vibes::dist::uniform<>>>::first = code::from(static_cast<bits>(f.to));
    }
}

} // namespace profile
