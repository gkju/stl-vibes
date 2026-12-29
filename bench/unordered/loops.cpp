// Loops and other uses of iterators, in containers of 1 to 100,000 elements. Prints nanoseconds per element or call.
//
//     g++ -std=c++20 -O3 -DNDEBUG -march=native -Iinclude bench/unordered/loops.cpp -o loops
//     ./loops <std|unordered|fast> <long-set|long-map|short-map|text-map> <rounds> <elements>...
//
// long: 64-bit integers. short: strings of 4 to 12 characters. text: 20 to 60. Run each container in a process of its
// own, because the memory that one has freed slows down the next.
// For *find(k) in a set of integers, Clang doesn't search in std: it knows that the key that is found equals k.
#include <vibes/fast_unordered.hpp>
#include <vibes/unordered.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

long number(long k) { return k; }
long number(const std::string& k) { return static_cast<long>(k.size()) + k[0]; }

template<class F>
[[gnu::noinline]] double time(std::size_t calls, F f) {
    const auto start = std::chrono::steady_clock::now();
    const long result = f();
    asm volatile("" : : "r"(result) : "memory");
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / static_cast<double>(calls);
}

template<class C, class MakeKey>
void run(const char* what, std::size_t n, int rounds, MakeKey make) {
    using Key = typename C::key_type;
    constexpr bool is_map = !std::is_same_v<Key, typename C::value_type>;
    const std::size_t count = std::max<std::size_t>(1, 2000 / n), all = n * count; // Several small ones, or a large one.
    std::mt19937_64 random(n + 1);
    std::unordered_set<Key> known;
    std::vector<std::pair<std::size_t, Key>> keys;
    while (keys.size() < all)
        if (Key k = make(random); known.insert(k).second) keys.push_back({keys.size() / n, k});
    std::shuffle(keys.begin(), keys.end(), random);
    std::vector<C> full(count);
    const auto add = [](C& c, const Key& k) { if constexpr (is_map) return c.emplace(k, 1).second; else return c.insert(k).second; };
    for (const auto& [i, k] : keys) add(full[i], k);
    const std::vector<C> holes = [&] { auto h = full; for (std::size_t i = 0; i < all; i += 2) h[keys[i].first].erase(keys[i].second); return h; }();
    std::vector<std::pair<std::size_t, Key>> lookups;
    for (std::size_t i = 0; i < std::max<std::size_t>(all, 20000); ++i) lookups.push_back(keys[random() % all]);

    std::vector<std::pair<const char*, std::vector<double>>> times;
    const auto note = [&](const char* operation, double ns) {
        auto at = std::find_if(times.begin(), times.end(), [&](const auto& t) { return !std::strcmp(t.first, operation); });
        if (at == times.end()) at = times.insert(at, {operation, {}});
        at->second.push_back(ns);
    };
    const auto walk = [&](const std::vector<C>& in, std::size_t elements) {
        const std::size_t times_over = std::max<std::size_t>(1, 20000 / all);
        return time(elements * times_over, [&] {
            long total = 0;
            for (std::size_t t = 0; t < times_over; ++t)
                for (const C& c : in)
                    for (const auto& e : c)
                        if constexpr (is_map) total += number(e.first) + e.second; else total += number(e);
            return total;
        });
    };
    for (int round = 0; round < rounds; ++round) {
        note("loop", walk(full, all));
        if (n > 1) note("loop after erasing half", walk(holes, all / 2));
        if constexpr (is_map)
            note("loop over values", time(all, [&] {
                long total = 0;
                for (const C& c : full)
                    for (auto it = c.begin(); it != c.end(); ++it) total += it->second;
                return total;
            }));
        note("find", time(lookups.size(), [&] {
            long total = 0;
            for (const auto& [i, k] : lookups) total += full[i].find(k) != full[i].end();
            return total;
        }));
        if constexpr (is_map)
            note("find(k)->second", time(lookups.size(), [&] {
                long total = 0;
                for (const auto& [i, k] : lookups) total += full[i].find(k)->second;
                return total;
            }));
        else
            note("*find(k)", time(lookups.size(), [&] {
                long total = 0;
                for (const auto& [i, k] : lookups) total += number(*full[i].find(k));
                return total;
            }));
        std::vector<C> made(count);
        note("insert", time(all, [&] {
            long total = 0;
            for (const auto& [i, k] : keys) total += add(made[i], k);
            return total;
        }));
        note("insert, key present", time(all, [&] {
            long total = 0;
            for (const auto& [i, k] : keys) total += add(made[i], k);
            return total;
        }));
        note("erase(find(k))", time(all, [&] {
            for (const auto& [i, k] : keys) made[i].erase(made[i].find(k));
            return 0l;
        }));
    }
    for (auto& [operation, t] : times) {
        std::nth_element(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(t.size() / 2), t.end());
        std::printf("%s,%zu,\"%s\",%.3f\n", what, n, operation, t[t.size() / 2]);
    }
    std::fflush(stdout);
}

template<template<class...> class Set, template<class...> class Map>
int choose(const char* what, std::size_t n, int rounds) {
    const auto integer = [](auto& random) { return static_cast<long>(random()); };
    const auto text = [](std::size_t from, std::size_t to) {
        return [=](auto& random) {
            std::string s(from + random() % (to - from + 1), 'a');
            for (char& c : s) c = "abcdefghijklmnopqrstuvwxyz0123456789"[random() % 36];
            return s;
        };
    };
    const std::string_view w = what;
    if (w == "long-set") run<Set<long>>(what, n, rounds, integer);
    else if (w == "long-map") run<Map<long, long>>(what, n, rounds, integer);
    else if (w == "short-map") run<Map<std::string, int>>(what, n, rounds, text(4, 12));
    else if (w == "text-map") run<Map<std::string, int>>(what, n, rounds, text(20, 60));
    else return 1;
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    int bad = argc < 5;
    for (int a = 4; a < argc && !bad; ++a) {
        const std::string_view container = argv[1];
        const auto n = static_cast<std::size_t>(std::atoll(argv[a]));
        const int rounds = std::atoi(argv[3]);
        if (container == "std") bad = choose<std::unordered_set, std::unordered_map>(argv[2], n, rounds);
        else if (container == "unordered") bad = choose<vibes::unordered_set, vibes::unordered_map>(argv[2], n, rounds);
        else if (container == "fast") bad = choose<vibes::fast_unordered_set, vibes::fast_unordered_map>(argv[2], n, rounds);
        else bad = 1;
    }
    if (bad) std::fputs("see the first lines of loops.cpp\n", stderr);
    return bad;
}
