// Keys and values that a lookup found, passed straight back to the same container.
// A call may move them before it is done with them.
#pragma once

#include "keys.hpp"

#include <map>
#include <random>
#include <set>

// Leaves changes waiting where the container can do that.
void add_later(auto& c, const auto&... x) {
    if constexpr (requires { c.only_insert(x...); }) c.only_insert(x...);
    else if constexpr (requires { c.try_emplace(x...); }) c.try_emplace(x...);
    else c.insert(x...);
}
void remove_later(auto& c, const auto& k) {
    if constexpr (requires { c.only_erase(k); }) c.only_erase(k);
    else c.erase(k);
}
// Two at once. Looking for one can end the other, but not when nothing to them waits.
template<class C, class K>
auto find_both(const C& c, const K& a, const K& b) {
    c.find(a);
    c.find(b);
    return std::pair(c.find(a), c.find(b));
}
// 63 keys are one full leaf, and up to 31 have no tree.
int some_size(auto& rng) { return rng() % 2 ? 63 : 1 + static_cast<int>(rng() % (rng() % 2 ? 40 : 300)); }
auto& any_of(auto& model, auto& rng) { return *std::next(model.begin(), static_cast<long>(rng() % model.size())); }

template<class Set>
void found_keys_as_arguments(std::uint64_t seed, int rounds = 3000) {
    using K = typename Set::key_type;
    std::mt19937_64 rng(seed);
    for (int round = 0; round < rounds; ++round) {
        Set s;
        std::set<K, typename Set::key_compare> model;
        const auto key = [&] { return static_cast<K>(rng() % 2000); };
        for (int i = some_size(rng); i > 0; --i) {
            const K k = key();
            add_later(s, k), model.insert(k);
            if (rng() % 8 == 0) {
                const K gone = key();
                remove_later(s, gone), model.erase(gone);
            }
        }
        if (model.empty()) continue;
        K a = any_of(model, rng), b = any_of(model, rng);
        const auto check = [&](const auto& found, auto want) { CHECK(found ? want != model.end() && *found == *want : want == model.end()); };
        const Set& reads = s;
        switch (round % 7) {
        case 0: check(s.lower_bound(*s.find(a)), model.lower_bound(a)); break;
        case 1: check(reads.upper_bound(*reads.find(a)), model.upper_bound(a)); break;
        case 2: {
            if (model.key_comp()(b, a)) std::swap(a, b);
            const auto [lo, hi] = find_both(s, a, b);
            auto m = model.lower_bound(a);
            s.for_each(*lo, *hi, [&](const K& k) { CHECK(m != model.end() && k == *m); ++m; });
            CHECK(m == model.lower_bound(b));
            break;
        }
        case 3: CHECK(!s.insert(*s.find(a))); break;
        case 4: CHECK(s.erase(*s.find(a)) && model.erase(a)); break;
        case 5: check(s.find(*s.find(a)), model.find(a)); break;
        case 6: CHECK(s.contains(*s.find(a))); break;
        }
        CHECK(s.size() == model.size());
        auto m = model.begin();
        s.for_each([&](const K& k) { CHECK(k == *m); ++m; });
        check_tree(s);
    }
}

// value makes a V from a number.
template<class Map, class Make>
void found_values_as_arguments(std::uint64_t seed, Make value, int rounds = 6000) {
    using K = typename Map::key_type;
    using V = typename Map::value_type::second_type;
    using C = typename Map::key_compare;
    std::mt19937_64 rng(seed);
    for (int round = 0; round < rounds; ++round) {
        Map s;
        std::map<K, V, C> model;
        const auto key = [&]() -> K {
            if constexpr (std::is_same_v<K, std::string>) return value(rng() % 500);
            else return static_cast<K>(rng() % 500);
        };
        for (int i = some_size(rng); i > 0; --i) {
            const K k = key();
            const V v = value(rng() % 500);
            add_later(s, k, v), model.try_emplace(k, v);
            if (rng() % 8 == 0) {
                const K gone = key();
                remove_later(s, gone), model.erase(gone);
            }
        }
        if (model.empty()) continue;
        const auto [a, v] = any_of(model, rng);
        const K k = key();
        const auto check = [&](const auto& e, auto want) { CHECK(e ? want != model.end() && *e.key == want->first && *e.value == want->second : want == model.end()); };
        switch (round % 13) {
        case 0: case 1: CHECK(s.try_emplace(k, *s.find(a)) == model.try_emplace(k, v).second); break;
        case 2: case 3: CHECK(s.insert_or_assign(k, *s.find(a)) == model.insert_or_assign(k, v).second); break;
        case 4: CHECK(!s.insert_or_assign(a, *s.find(a))); break;
        default: if constexpr (std::is_same_v<K, V>) switch (round % 13) { // Follow a value to the next key.
            case 5: {
                const auto want = model.find(v);
                const auto got = s.find(*s.find(a));
                CHECK(got ? want != model.end() && *got == want->second : want == model.end());
                break;
            }
            case 6: CHECK(s.contains(*s.find(a)) == (model.count(v) != 0)); break;
            case 7: CHECK(s.erase(*s.find(a)) == (model.erase(v) != 0)); break;
            case 8: CHECK(s[*s.find(a)] == model[v]); break;
            case 9: if (model.count(v)) CHECK(s.at(*s.find(a)) == model.at(v)); break;
            case 10: check(s.lower_bound(*s.find(a)), model.lower_bound(v)); break;
            case 11: check(s.upper_bound(*s.find(a)), model.upper_bound(v)); break;
            case 12: {
                const V w = any_of(model, rng).second;
                CHECK(s.try_emplace(*s.find(a), w) == model.try_emplace(v, w).second);
                break;
            }
        } else if constexpr (vibes::detail::bminus::transparent<C> && std::is_arithmetic_v<V>) CHECK(s.contains(*s.find(a)) == (model.find(v) != model.end()));
        }
        CHECK(s.size() == model.size());
        auto m = model.begin();
        s.for_each([&](const K& x, const V& y) { CHECK(x == m->first && y == m->second); ++m; });
        check_tree(s);
    }
}
template<template<class...> class Map>
void found_values_as_arguments() {
    const auto number = [](std::uint64_t r) { return static_cast<std::uint32_t>(r); };
    const auto text = [](std::uint64_t r) { return std::to_string(r) + " and more than fits in place"; };
    found_values_as_arguments<Map<std::uint32_t, std::uint32_t>>(1, number);
    found_values_as_arguments<Map<double, double, std::greater<>>>(2, number);
    found_values_as_arguments<Map<std::uint32_t, std::uint64_t, std::less<>>>(3, number);
    found_values_as_arguments<Map<std::int64_t, std::string>>(4, text);
    found_values_as_arguments<Map<std::string, std::string>>(5, text, 1000); // Neither sorts nor waits.
}
