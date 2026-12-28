#pragma once

#include "check.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <type_traits>
#include <vector>

inline constexpr int patterns = 11;

template<class T>
std::vector<T> input(std::size_t n, int pattern, std::mt19937_64& rng) {
    using lim = std::numeric_limits<T>;
    const auto any = [&] {
        if constexpr (std::is_floating_point_v<T>) return static_cast<T>(static_cast<std::int64_t>(rng())) / T(1e9);
        else return static_cast<T>(rng());
    };
    const T low = lim::has_infinity ? -lim::infinity() : lim::lowest(), high = lim::has_infinity ? lim::infinity() : lim::max();
    std::vector<T> a(n);
    for (std::size_t i = 0; i < n; ++i) {
        switch (pattern) {
        case 0: a[i] = any(); break;
        case 1: a[i] = static_cast<T>(i); break;
        case 2: a[i] = static_cast<T>(n - i); break;
        case 3: a[i] = high; break;
        case 4: a[i] = low; break;
        case 5: a[i] = rng() % 2 ? low : high; break;
        case 6: a[i] = static_cast<T>(rng() % 300); break;
        case 7: a[i] = rng() % 3 ? T(42) : any(); break;
        case 8: a[i] = static_cast<T>(rng() % 1000 ? i % 1000 : 7); break;
        // Most keys in a narrow range that a sample barely splits.
        case 9: a[i] = rng() % 1000 ? static_cast<T>(rng() % 100000) : any(); break;
        case 10: a[i] = rng() % 4 ? T(0) : std::is_floating_point_v<T> ? -T(0) : T(1); break;
        }
    }
    return a;
}

// The same multiset of bit patterns, so 0.0 and -0.0 both survive.
template<class T>
std::uint64_t fingerprint(const T* a, std::size_t n) {
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i < n; ++i) {
        std::uint64_t x;
        if constexpr (sizeof(T) == 8) x = std::bit_cast<std::uint64_t>(a[i]);
        else if constexpr (sizeof(T) == 4) x = std::bit_cast<std::uint32_t>(a[i]);
        else x = static_cast<std::uint64_t>(a[i]);
        x = (x + 0x9e3779b97f4a7c15) * 0xbf58476d1ce4e5b9;
        sum += (x ^ x >> 31) * 0x94d049bb133111eb;
    }
    return sum;
}

// Sort with guard keys on both sides, at any offset from a cache line.
template<class T, class C, class F>
void check(const std::vector<T>& before, C comp, F sort, std::size_t shift = 0) {
    const auto n = before.size(), offset = 16 + (n + shift) % 32;
    std::vector<T> a(offset + n + 32, T(77));
    std::copy(before.begin(), before.end(), a.begin() + offset);
    sort(a.data() + offset, n);
    CHECK(std::is_sorted(a.begin() + offset, a.begin() + offset + n, comp));
    CHECK(fingerprint(a.data() + offset, n) == fingerprint(before.data(), n));
    for (std::size_t i = 0; i < a.size(); ++i) if (i < offset || i >= offset + n) CHECK(a[i] == T(77));
}
