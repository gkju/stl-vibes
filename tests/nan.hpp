#pragma once

// NaN has no place in an order, so sorting it may leave any order. But no key may get
// lost or change, neither NaN nor a number. Include after a header that defines CHECK.
#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <limits>
#include <random>
#include <type_traits>
#include <vector>

template<class T>
using word_of = std::conditional_t<sizeof(T) == 8, std::uint64_t, std::uint32_t>;

// NaN of either sign, with other payloads and signalling, among numbers. Often also
// infinities, which the vector sorts use as padding, and zeros of either sign.
template<class T>
std::vector<T> keys_with_nan(std::size_t n, std::mt19937_64& rng) {
    using lim = std::numeric_limits<T>;
    const auto quiet = std::bit_cast<word_of<T>>(lim::quiet_NaN()), infinity = std::bit_cast<word_of<T>>(lim::infinity());
    const T special[] = {lim::quiet_NaN(), -lim::quiet_NaN(), std::bit_cast<T>(quiet + 77), std::bit_cast<T>(infinity + 1),
                         lim::infinity(), -lim::infinity(), T(0), -T(0), lim::max(), lim::lowest(), lim::denorm_min()};
    // Partitioning gathers NaN at one end. So long inputs also get just a few, which then
    // meet numbers in a short part.
    const auto one_in = rng() % 2 ? 1 + rng() % 12 : 1 + n / (1 + rng() % 20);
    const auto kinds = rng() % 2 ? 4 : std::size(special);
    const bool few_values = rng() % 2;
    std::vector<T> a(n);
    for (T& x : a) {
        x = static_cast<T>(static_cast<std::int64_t>(rng())) / T(1e9);
        if (few_values) x = static_cast<T>(rng() % 9);
        if (rng() % one_in == 0) x = special[rng() % kinds];
    }
    return a;
}

template<class T>
std::vector<word_of<T>> sorted_bits(const T* a, std::size_t n) {
    std::vector<word_of<T>> bits(n);
    std::transform(a, a + n, bits.begin(), [](const T& x) { return std::bit_cast<word_of<T>>(x); });
    std::sort(bits.begin(), bits.end());
    return bits;
}

// 'sort' gets n keys, with others on both sides that it must leave alone.
template<class T, class F>
void check_with_nan(std::size_t n, std::mt19937_64& rng, F sort) {
    const auto before = keys_with_nan<T>(n, rng);
    const auto ahead = 16 + rng() % 32;
    std::vector<T> a(ahead + n + 32, T(77));
    std::copy(before.begin(), before.end(), a.begin() + ahead);
    sort(a.data() + ahead, a.data() + ahead + n);
    CHECK(sorted_bits(a.data() + ahead, n) == sorted_bits(before.data(), n));
    const auto untouched = [](T x) { return x == T(77); };
    CHECK(std::all_of(a.begin(), a.begin() + ahead, untouched) && std::all_of(a.end() - 32, a.end(), untouched));
}
