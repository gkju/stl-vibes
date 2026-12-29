#pragma once

#include "order_bits.hpp"

#include <array>
#include <cstddef>
#include <cstring>
#include <tuple>

// Keys that are nothing but a few numbers: integers, enums, pointers, floats, and pairs,
// tuples, arrays and structs of them. They can be hashed and compared without functions of
// the user's. A struct must have no padding, and equal values must have equal bytes.
namespace vibes::detail::plain {

template<class K>
concept number = (std::is_integral_v<K> || std::is_enum_v<K> || std::is_pointer_v<K> || std::is_same_v<K, float> || std::is_same_v<K, double>) && sizeof(K) <= 8;
template<class K>
inline constexpr bool grouped = false;
template<class A, class B>
inline constexpr bool grouped<std::pair<A, B>> = true;
template<class... T>
inline constexpr bool grouped<std::tuple<T...>> = true;
template<class T, std::size_t N>
inline constexpr bool grouped<std::array<T, N>> = true;
template<class K>
concept record = !number<K> && !grouped<K> && std::is_trivially_copyable_v<K> && std::has_unique_object_representations_v<K>;

template<class K>
constexpr bool usable() {
    if constexpr (number<K> || record<K>) return true;
    else if constexpr (grouped<K>) return []<std::size_t... I>(std::index_sequence<I...>) {
        return (usable<std::tuple_element_t<I, K>>() && ...);
    }(std::make_index_sequence<std::tuple_size_v<K>>());
    else return false;
}

// For iterators that point nowhere. Many structs can only be made from their numbers.
template<class K>
K some_key() noexcept {
    if constexpr (record<K> && !std::is_default_constructible_v<K>) return std::bit_cast<K>(std::array<unsigned char, sizeof(K)>());
    else return K();
}

// Numbers that are close stay close, also around zero.
template<number K>
std::uint64_t to_word(K k) noexcept {
    if constexpr (std::is_pointer_v<K>) return reinterpret_cast<std::uintptr_t>(k);
    else if constexpr (std::is_floating_point_v<K>) return order_code<K>::to(k); // -0.0 becomes 0.0.
    else return static_cast<std::uint64_t>(k); // Extends the sign.
}
template<number K>
K from_word(std::uint64_t w) noexcept {
    if constexpr (std::is_pointer_v<K>) return reinterpret_cast<K>(static_cast<std::uintptr_t>(w));
    else if constexpr (std::is_floating_point_v<K>) return order_code<K>::from(static_cast<typename order_code<K>::bits>(w));
    else return static_cast<K>(w);
}

// Joins numbers to words, two small ones in each, the first of them in the high half.
template<std::size_t Words>
struct joined {
    std::uint64_t word[Words] = {};
    std::size_t n = 0;
    bool half = false;

    void add(std::uint64_t w, std::size_t bytes) noexcept {
        if (bytes == 8) {
            n += half;
            half = false;
            word[n++] = w;
        } else if (half) {
            word[n++] |= static_cast<std::uint32_t>(w);
            half = false;
        } else {
            word[n] = w << 32;
            half = true;
        }
    }
    template<class K>
    void add_all(const K& k) noexcept {
        if constexpr (number<K>) add(to_word(k), sizeof(K));
        else if constexpr (grouped<K>) std::apply([&](const auto&... part) { (add_all(part), ...); }, k);
        else {
            std::uint32_t part[(sizeof(K) + 3) / 4] = {};
            std::memcpy(part, &k, sizeof k);
            for (const std::uint32_t p : part) add(p, 4);
        }
    }
};
// One word for each number is always enough.
template<class K>
constexpr std::size_t most_words() {
    if constexpr (number<K>) return 1;
    else if constexpr (grouped<K>) return []<std::size_t... I>(std::index_sequence<I...>) {
        return (most_words<std::tuple_element_t<I, K>>() + ... + 0);
    }(std::make_index_sequence<std::tuple_size_v<K>>());
    else return (sizeof(K) + 7) / 8;
}
template<class K>
auto words_of(const K& k) noexcept {
    joined<most_words<K>()> j;
    j.add_all(k);
    return j;
}

// Whether a key is stored as one number of 4 or 8 bytes, and which.
template<class K>
constexpr bool two_small() {
    if constexpr (grouped<K>) {
        if constexpr (std::tuple_size_v<K> == 2) {
            using A = std::tuple_element_t<0, K>;
            using B = std::tuple_element_t<1, K>;
            return number<A> && number<B> && sizeof(A) <= 4 && sizeof(B) <= 4;
        } else return false;
    } else return false;
}
template<class K>
inline constexpr bool whole = number<K> || two_small<K>() || (record<K> && (sizeof(K) == 4 || sizeof(K) == 8));

template<class K> requires whole<K>
struct code {
    using type = std::conditional_t<(number<K> || record<K>) && sizeof(K) <= 4, std::uint32_t, std::uint64_t>;

    static type to(const K& k) noexcept {
        if constexpr (number<K>) return static_cast<type>(to_word(k));
        else if constexpr (sizeof(type) == 4) return std::bit_cast<type>(k);
        else return words_of(k).word[0];
    }
    static K from(type c) noexcept {
        if constexpr (number<K>) return from_word<K>(c);
        else if constexpr (sizeof(type) == 4) return std::bit_cast<K>(c);
        else if constexpr (grouped<K>) return K{from_word<std::tuple_element_t<0, K>>(c >> 32), from_word<std::tuple_element_t<1, K>>(static_cast<std::uint32_t>(c))};
        else return std::bit_cast<K>(std::array<std::uint32_t, 2>{static_cast<std::uint32_t>(c >> 32), static_cast<std::uint32_t>(c)});
    }
    // For hashing. Keys that are close have numbers that are close.
    static std::uint64_t number_of(type c) noexcept {
        if constexpr (sizeof(type) == 4 && std::is_signed_v<K>) return static_cast<std::uint64_t>(std::int64_t{static_cast<std::int32_t>(c)});
        else return c;
    }
};

template<class K>
bool same(const K& a, const K& b) noexcept {
    if constexpr (std::is_floating_point_v<K>) {
        using bits = typename order_code<K>::bits;
        return std::bit_cast<bits>(a + K(0)) == std::bit_cast<bits>(b + K(0)); // -0.0 + 0.0 is 0.0.
    } else if constexpr (number<K>) return a == b;
    else if constexpr (grouped<K>) return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return (same(std::get<I>(a), std::get<I>(b)) && ...);
    }(std::make_index_sequence<std::tuple_size_v<K>>());
    else return !std::memcmp(&a, &b, sizeof a);
}

} // namespace vibes::detail::plain
