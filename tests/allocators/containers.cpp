// Every container with both allocators does what std's does.
#include "check.hpp"

#include <vibes/huge.hpp>
#include <vibes/pooled.hpp>
#include <vibes/tuned.hpp>

#include <map>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

template<class K> K key(std::uint64_t n) {
    if constexpr (std::is_same_v<K, std::string>) return "key " + std::to_string(n) + (n % 3 ? "" : ", which is too long for the string itself");
    else return static_cast<K>(n);
}
template<class S> constexpr bool is_map = requires { typename S::mapped_type; };

// Fills, changes, copies, moves and swaps some containers in random order.
template<class S>
void replay(std::size_t range, int steps) {
    using K = typename S::key_type;
    using model = std::map<K, int>;
    std::mt19937_64 rng(3);
    std::vector<S> mine(5);
    std::vector<model> right(5);
    const auto same = [&](const S& s, const model& m) {
        CHECK(s.size() == m.size());
        std::size_t n = 0;
        for (const auto& [k, v] : m) {
            CHECK(s.contains(k));
            if constexpr (is_map<S>) CHECK(s.at(k) == v);
            ++n;
        }
        CHECK(n == m.size());
    };
    for (int i = 0; i < steps; ++i) {
        const std::size_t a = rng() % 5, b = rng() % 5;
        const K k = key<K>(rng() % range);
        switch (rng() % 64) {
        case 0: mine[a] = mine[b]; right[a] = right[b]; break;
        case 1: if (a != b) { mine[a] = std::move(mine[b]); mine[b].clear(); right[a] = std::exchange(right[b], {}); } break;
        case 2: swap(mine[a], mine[b]); right[a].swap(right[b]); break;
        case 3: if (rng() % 8 == 0) { mine[a].clear(); right[a].clear(); } break;
        case 4: { S copy(mine[a]); same(copy, right[a]); break; }
        default:
            if (rng() % 8 < 5) {
                const bool fresh = right[a].try_emplace(k, i).second;
                if constexpr (is_map<S>) CHECK(mine[a].insert({k, i}).second == fresh);
                else CHECK(mine[a].insert(k).second == fresh);
            } else CHECK(mine[a].erase(k) == right[a].erase(k));
        }
    }
    for (std::size_t i = 0; i < 5; ++i) same(mine[i], right[i]);
}

template<class S>
void both_sizes() {
    replay<S>(60, 6000);
    replay<S>(5000, 60000);
}
// Large enough for blocks of the system.
template<class S>
void large(bool in_order) {
    S s;
    for (std::uint64_t i = 0; i < 700000; ++i) s.insert({i * 0x9e3779b97f4a7c15u, i});
    S copy = s;
    std::uint64_t before = 0, sum = 0;
    for (const auto& e : copy) {
        CHECK(!in_order || sum == 0 || e.first > before);
        before = e.first;
        sum += e.second;
    }
    CHECK(sum == 700000ull * 699999 / 2);
    for (std::uint64_t i = 0; i < 700000; i += 2) CHECK(s.erase(i * 0x9e3779b97f4a7c15u) == 1);
    for (std::uint64_t i = 0; i < 700000; ++i) CHECK(s.contains(i * 0x9e3779b97f4a7c15u) == (i % 2 == 1));
}

// Containers can go to another thread, and swap with any other.
void between_threads() {
    vibes::pooled::map<int, std::string> a;
    for (int i = 0; i < 1000; ++i) a.emplace(i, std::to_string(i));
    std::thread([m = std::move(a)]() mutable {
        CHECK(m.size() == 1000);
        for (int i = 0; i < 1000; i += 2) m.erase(i);
        CHECK(m.size() == 500);
    }).join();
    vibes::pooled::set<int> b{1, 2, 3}, c{3, 4};
    std::thread([&] { vibes::pooled::set<int> d{5, 6, 7}; b.swap(c); c.swap(d); }).join();
    CHECK(b.size() == 2 && *b.begin() == 3 && c.size() == 3 && *c.begin() == 5);
}

// A choice with an allocator, as tools/profile writes it.
template<> struct vibes::choice<"pool"> { using distribution = void; template<class T> using allocator = vibes::pool_allocator<T>; };
template<> struct vibes::choice<"huge"> { using distribution = vibes::dist::uniform<>; template<class T> using allocator = vibes::huge_allocator<T>; };
template<> struct vibes::choice<"old"> { using distribution = vibes::dist::uniform<>; };
template<class T> struct own_allocator : std::allocator<T> {
    own_allocator() = default;
    template<class U> own_allocator(const own_allocator<U>&) {}
    template<class U> struct rebind { using other = own_allocator<U>; };
};
static_assert(std::is_same_v<vibes::tuned_set<"pool", int>, vibes::pooled::fastset<int>>);
static_assert(std::is_same_v<vibes::tuned_map<"pool", int, long>, vibes::pooled::fastmap<int, long>>);
static_assert(std::is_same_v<vibes::tuned_set<"huge", int>, vibes::huge::distset<int>>);
static_assert(std::is_same_v<vibes::tuned_map<"huge", int, long>, vibes::huge::distmap<int, long>>);
static_assert(std::is_same_v<vibes::tuned_set<"old", int>, vibes::distset<int>>);
static_assert(std::is_same_v<vibes::tuned_set<"none", int>, vibes::fastset<int>>);
static_assert(std::is_same_v<vibes::tuned_set<"pool", int, std::less<int>, own_allocator<int>>, vibes::fastset<int, std::less<int>, own_allocator<int>>>);
// No state, so nothing gets larger.
static_assert(sizeof(vibes::pooled::map<int, int>) == sizeof(vibes::map<int, int>) && sizeof(vibes::huge::unordered_map<int, int>) == sizeof(vibes::unordered_map<int, int>));

template<template<class...> class Map, template<class...> class Set>
void maps_and_sets() {
    both_sizes<Map<int, int>>();
    both_sizes<Map<std::string, int>>();
    both_sizes<Set<std::uint64_t>>();
    both_sizes<Set<std::string>>();
}

int main() {
    maps_and_sets<vibes::pooled::map, vibes::pooled::set>();
    maps_and_sets<vibes::pooled::fastmap, vibes::pooled::fastset>();
    maps_and_sets<vibes::pooled::unordered_map, vibes::pooled::unordered_set>();
    maps_and_sets<vibes::pooled::fast_unordered_map, vibes::pooled::fast_unordered_set>();
    both_sizes<vibes::pooled::distset<int>>();
    both_sizes<vibes::pooled::distmap<int, int>>();
    maps_and_sets<vibes::huge::map, vibes::huge::set>();
    maps_and_sets<vibes::huge::fastmap, vibes::huge::fastset>();
    maps_and_sets<vibes::huge::unordered_map, vibes::huge::unordered_set>();
    maps_and_sets<vibes::huge::fast_unordered_map, vibes::huge::fast_unordered_set>();
    using u64 = std::uint64_t;
    large<vibes::huge::map<u64, u64>>(true);
    large<vibes::huge::fastmap<u64, u64>>(true);
    large<vibes::huge::distmap<u64, u64>>(true);
    large<vibes::huge::unordered_map<u64, u64>>(false);
    large<vibes::huge::fast_unordered_map<u64, u64>>(false);
    large<vibes::pooled::map<u64, u64>>(true);
    between_threads();
}
