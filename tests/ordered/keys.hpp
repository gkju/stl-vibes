#pragma once

#include "inspect.hpp"

#include <algorithm>
#include <cstdint>
#include <iterator>
#include <limits>
#include <random>
#include <set>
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

// Texts of 0 to 20 bytes that agree in the first few, mostly in sets that fit in
// one leaf, so that many share their first 8 bytes.
template<template<class...> class Set, class Compare>
void short_texts() {
    std::mt19937_64 rng(7);
    const auto text = [&](std::size_t same) {
        if (same == 17) { // Many keys that differ only in how many zeros they end with.
            std::string s(rng() % 9, '\0');
            for (std::size_t i = 0; i < std::min<std::size_t>(2, s.size()); ++i) s[i] = static_cast<char>('a' + rng() % 5);
            return s;
        }
        std::string s(rng() % 21, 'x');
        for (std::size_t i = std::min(same, s.size()); i < s.size(); ++i) s[i] = "\0ab\xff"[rng() % 4];
        return s;
    };
    for (int round = 0; round < 600; ++round) {
        const std::size_t shared = round % 8 ? rng() % 17 : 17, n = rng() % (round % 8 ? 10 : 200);
        Set<std::string, Compare> s;
        std::set<std::string, Compare> model;
        for (std::size_t i = 0; i < n; ++i) {
            const std::string k = text(shared);
            CHECK(static_cast<bool>(s.insert(k).second) == model.insert(k).second);
        }
        CHECK(s.size() == model.size());
        const auto ask = [&](const std::string& k) {
            CHECK(s.contains(k) == model.contains(k));
            const auto f = s.find(k);
            CHECK((f != s.end()) == model.contains(k) && (f == s.end() || *f == k));
            const auto l = s.lower_bound(k), u = s.upper_bound(k);
            const auto ml = model.lower_bound(k), mu = model.upper_bound(k);
            CHECK((l == s.end()) == (ml == model.end()) && (l == s.end() || *l == *ml));
            CHECK((u == s.end()) == (mu == model.end()) && (u == s.end() || *u == *mu));
        };
        for (int i = 0; i < 30; ++i) ask(text(shared));
        for (const auto& k : model) ask(k);
        while (!model.empty()) {
            const std::string k = *std::next(model.begin(), static_cast<long>(rng() % model.size()));
            CHECK(s.erase(k) == 1 && s.erase(k) == 0);
            model.erase(k);
            ask(k); // Erasing may leave the prefix of the old key above the leaves.
            if (model.size() % 16 == 0) for (const auto& other : model) ask(other);
        }
        CHECK(s.empty());
    }
}

// Small sets of texts with an order of their own, which can't be searched by the first
// bytes: every size up to 9, every key and every gap, and every place for a new key.
struct by_text {
    bool operator()(const std::string& a, const std::string& b) const { return a < b; }
};
template<template<class...> class Set>
void own_order_texts() {
    const auto text = [](int i) { return std::string(static_cast<std::size_t>(i % 3) * 9, 'x').insert(0, 1, static_cast<char>('a' + i)); };
    for (int n = 0; n < 10; ++n) for (int q = 0; q <= 2 * n; ++q) { // The set has the odd ones.
        Set<std::string, by_text> s;
        std::set<std::string, by_text> model;
        for (int i = 0; i < n; ++i) {
            const std::string k = text(2 * ((i * 7 + q) % n) + 1); // 7 has no factor in common with most sizes.
            CHECK(static_cast<bool>(s.insert(k).second) == model.insert(k).second);
        }
        for (int i = 0; i < n; ++i) CHECK(static_cast<bool>(s.insert(text(2 * i + 1)).second) == model.insert(text(2 * i + 1)).second);
        const std::string k = text(q);
        const auto same = [&] {
            CHECK(s.size() == model.size() && s.contains(k) == model.contains(k) && (s.find(k) != s.end()) == model.contains(k));
            CHECK(std::distance(s.begin(), s.lower_bound(k)) == std::distance(model.begin(), model.lower_bound(k)));
            CHECK(std::distance(s.begin(), s.upper_bound(k)) == std::distance(model.begin(), model.upper_bound(k)));
            auto m = model.begin();
            for (const auto& x : s) CHECK(m != model.end() && x == *m++);
        };
        same();
        const auto r = s.insert(k);
        CHECK(r.second == model.insert(k).second && *r.first == k);
        same();
        CHECK(s.erase(k) == 1 && model.erase(k) == 1);
        same();
    }
}

// The cases multiply compile time, so the build splits them into parts.
#ifndef VIBES_TEST_PART
#define VIBES_TEST_PART -1
#endif
constexpr bool in_part(int p) { return VIBES_TEST_PART < 0 || VIBES_TEST_PART == p; }
