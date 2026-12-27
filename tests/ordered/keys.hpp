#pragma once

#include "inspect.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <string>
#include <type_traits>
#include <utility>

struct pair_key {
    int a, b;
    friend bool operator==(const pair_key&, const pair_key&) = default;
};
struct large_key { // Too large to copy into the tree of a vibes::set.
    std::int64_t a, b, c, d, e;
    friend bool operator==(const large_key&, const large_key&) = default;
    friend bool operator<(const large_key& x, const large_key& y) { return x.a < y.a; }
};
struct by_b_then_a {
    bool operator()(const pair_key& x, const pair_key& y) const { return x.b != y.b ? x.b < y.b : x.a < y.a; }
};
struct stateful {
    int modulus = 1 << 30;
    bool operator()(int a, int b) const { return a % modulus < b % modulus; }
};

template<class K>
K make_key(std::uint64_t r) {
    if constexpr (std::is_same_v<K, std::string>) {
        // Shared prefixes, embedded zeros and high bytes all stress the codes.
        static const char* const heads[] = {"", "a", "prefix--", "prefix--long-shared-part-", "\xff\xfe", "zz"};
        std::string s = heads[r % 6];
        r /= 6;
        for (int i = static_cast<int>(r % 5); i > 0; --i) { r = r / 5 + 7; s += static_cast<char>(r % 3 ? 'a' + r % 4 : 0); }
        return s;
    }
    else if constexpr (std::is_same_v<K, pair_key>) return {static_cast<int>(r % 64) - 32, static_cast<int>(r / 64 % 64) - 32};
    else if constexpr (std::is_same_v<K, large_key>) return {static_cast<std::int64_t>(r % 5000), 1, 2, 3, static_cast<std::int64_t>(r % 5000)};
    else if constexpr (std::is_same_v<K, std::pair<int, short>>) return {static_cast<int>(r % 64) - 32, static_cast<short>(r / 64 % 64)};
    else if constexpr (std::is_floating_point_v<K>) {
        if (r % 97 == 0) return r % 2 ? K(0.0) : K(-0.0);
        if (r % 97 == 1) return r % 2 ? std::numeric_limits<K>::infinity() : -std::numeric_limits<K>::infinity();
        return static_cast<K>(static_cast<std::int64_t>(r % 8191) - 4000) / 7;
    }
    else {
        if (r % 211 == 0) return std::numeric_limits<K>::max();
        if (r % 211 == 1) return std::numeric_limits<K>::min();
        return static_cast<K>(r % 6007 * 0x9e3779b97f4a7c15ull >> (sizeof(K) >= 4 ? 7 : 3));
    }
}

template<class A, class B>
void same(const A& a, const B& b) {
    CHECK(a.size() == b.size() && a.empty() == b.empty());
    CHECK(std::equal(a.begin(), a.end(), b.begin(), b.end()));
}

// The cases multiply compile time, so the build splits them into parts.
#ifndef VIBES_TEST_PART
#define VIBES_TEST_PART -1
#endif
constexpr bool in_part(int p) { return VIBES_TEST_PART < 0 || VIBES_TEST_PART == p; }
