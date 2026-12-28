#pragma once

#include <bit>
#include <cstdint>
#include <functional>
#include <type_traits>
#include <utility>

// Keys as unsigned numbers in the same order. The distribution-aware containers and
// the recorder see every key this way.
namespace vibes::detail {

template<class K> struct order_code; // Not defined for keys that do not fit in 8 bytes.

template<class K> requires(std::is_integral_v<K> && !std::is_same_v<K, bool> && sizeof(K) <= 8)
struct order_code<K> {
    using bits = std::conditional_t<sizeof(K) <= 4, std::uint32_t, std::uint64_t>;
    static constexpr bits flip = std::is_signed_v<K> ? bits{1} << (sizeof(bits) * 8 - 1) : bits{0};
    static constexpr bits to(K k) noexcept { return static_cast<bits>(k) ^ flip; }
    static constexpr K from(bits b) noexcept { return static_cast<K>(b ^ flip); }
};
template<class T>
struct order_code<T*> {
    using bits = std::uint64_t;
    static bits to(T* p) noexcept { return reinterpret_cast<std::uintptr_t>(p); }
    static T* from(bits b) noexcept { return reinterpret_cast<T*>(static_cast<std::uintptr_t>(b)); }
};
// Negative numbers have all bits inverted, others only the sign. -0.0 becomes 0.0.
template<class K> requires(std::is_same_v<K, float> || std::is_same_v<K, double>)
struct order_code<K> {
    using bits = std::conditional_t<sizeof(K) == 4, std::uint32_t, std::uint64_t>;
    using signed_bits = std::make_signed_t<bits>;
    static constexpr int top = sizeof(bits) * 8 - 1;
    static constexpr bits to(K k) noexcept {
        const auto b = std::bit_cast<bits>(k + K(0));
        return b ^ (static_cast<bits>(std::bit_cast<signed_bits>(b) >> top) | bits{1} << top);
    }
    static constexpr K from(bits b) noexcept {
        const bits negative = static_cast<bits>(std::bit_cast<signed_bits>(static_cast<bits>(~b)) >> top);
        return std::bit_cast<K>(b ^ (negative | bits{1} << top));
    }
};
template<class A, class B> requires(sizeof(typename order_code<A>::bits) == 4 && sizeof(typename order_code<B>::bits) == 4)
struct order_code<std::pair<A, B>> {
    using bits = std::uint64_t;
    static constexpr bits to(const std::pair<A, B>& p) noexcept { return bits{order_code<A>::to(p.first)} << 32 | order_code<B>::to(p.second); }
    static constexpr std::pair<A, B> from(bits b) noexcept {
        return {order_code<A>::from(static_cast<std::uint32_t>(b >> 32)), order_code<B>::from(static_cast<std::uint32_t>(b))};
    }
};

template<class K>
concept has_order_code = requires { typename order_code<K>::bits; };

template<class C, class K>
constexpr bool sorts_up = std::is_same_v<C, std::less<K>> || std::is_same_v<C, std::less<>>;
template<class C, class K>
constexpr bool sorts_down = std::is_same_v<C, std::greater<K>> || std::is_same_v<C, std::greater<>>;

// The code under a comparator.
template<class K, class C> requires(has_order_code<K> && (sorts_up<C, K> || sorts_down<C, K>))
struct order_bits {
    using bits = typename order_code<K>::bits;
    static constexpr bits flip = sorts_down<C, K> ? static_cast<bits>(~bits{0}) : bits{0};
    static bits to(const K& k) noexcept { return order_code<K>::to(k) ^ flip; }
    static K from(bits b) noexcept { return order_code<K>::from(b ^ flip); }
};

} // namespace vibes::detail
