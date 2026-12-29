// Times what changes vibes::unordered_map and unordered_set, for elements of the user's own types too.
//
//     g++ -std=c++20 -O3 -DNDEBUG -march=native -Iinclude bench/unordered/changes.cpp -o changes
//     ./changes <std|unordered> <kind> <rounds> <elements>...
//
// Kinds: long (64-bit integers), text (keys of 20 to 60 characters), point (a plain struct as value), counter (a
// struct with a constructor), owner (a struct with a string and a destructor), shared (a std::shared_ptr as value),
// point-set (a struct as key), shared-set (a std::shared_ptr as key).
// Prints the kind, the elements in a container, the operation and nanoseconds per element or call.
#include <vibes/unordered.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

struct point {
    int x, y;
    friend bool operator==(const point&, const point&) = default;
};
struct point_hash {
    std::size_t operator()(const point& p) const noexcept { return static_cast<std::size_t>(p.x) * 0x9e3779b97f4a7c15u ^ static_cast<std::size_t>(p.y); }
};
struct counter {
    long n = 0;
    counter() = default;
    counter(long x) : n(x) {}
    counter(const counter& o) : n(o.n) {}
    counter& operator=(const counter&) = default;
};
struct owner {
    std::string name;
    long n = 0;
    owner() = default;
    owner(long x) : n(x) {}
    ~owner() { n = -1; asm volatile("" : : "m"(n)); }
    owner(const owner&) = default;
    owner(owner&&) noexcept = default;
    owner& operator=(const owner&) = default;
    owner& operator=(owner&&) noexcept = default;
};
long number(long k) { return k; }
long number(const point& p) { return p.x; }
long number(const counter& c) { return c.n; }
long number(const owner& o) { return o.n; }
using shared = std::shared_ptr<long>;
long number(const shared& p) { return p ? *p : 0; }
const shared one = std::make_shared<long>(3);
template<class T> T value(long n) {
    if constexpr (std::is_same_v<T, point>) return point{static_cast<int>(n), 1};
    else if constexpr (std::is_same_v<T, shared>) return one;
    else return T(n);
}

template<class F>
[[gnu::noinline]] double time(std::size_t calls, F f) {
    const auto start = std::chrono::steady_clock::now();
    const long result = f();
    asm volatile("" : : "r"(result) : "memory");
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / static_cast<double>(calls);
}

// Many small containers, or one large one. A step of a loop goes to the next container.
template<class C, class Make>
void run(const char* kind, std::size_t n, int rounds, Make make) {
    using Key = typename C::key_type;
    constexpr bool is_map = requires { typename C::mapped_type; };
    const std::size_t count = std::max<std::size_t>(1, 20000 / n), all = count * n;
    std::mt19937_64 random(n);
    std::vector<std::pair<std::size_t, Key>> keys;
    {
        std::vector<C> check(count);
        while (keys.size() < all) {
            const std::size_t i = keys.size() % count;
            Key k = make(random);
            bool fresh;
            if constexpr (is_map) fresh = check[i].try_emplace(k).second;
            else fresh = check[i].insert(k).second;
            if (fresh) keys.emplace_back(i, std::move(k));
        }
    }
    auto shuffled = keys;
    std::shuffle(shuffled.begin(), shuffled.end(), random);

    std::vector<std::pair<std::string, std::vector<double>>> times;
    const auto note = [&](const char* operation, double t) {
        auto it = std::find_if(times.begin(), times.end(), [&](const auto& x) { return x.first == operation; });
        if (it == times.end()) it = times.insert(it, {operation, {}});
        it->second.push_back(t);
    };
    // Fills empty containers with add(container, key), then does it again with keys that are there.
    const auto both = [&](const std::string& operation, auto add) {
        std::vector<C> made(count);
        const auto go = [&](const auto& from) {
            return time(all, [&] {
                long total = 0;
                for (const auto& [i, k] : from) total += add(made[i], k);
                return total;
            });
        };
        note(operation.c_str(), go(keys));
        note((operation + ", key present").c_str(), go(shuffled));
        return made;
    };
    for (int r = 0; r < rounds; ++r) {
        if constexpr (is_map) {
            using M = typename C::mapped_type;
            both("operator[]", [](C& c, const Key& k) { return number(c[k]); });
            both("try_emplace", [](C& c, const Key& k) { return static_cast<long>(c.try_emplace(k, value<M>(3)).second); });
            both("emplace", [](C& c, const Key& k) { return static_cast<long>(c.emplace(k, value<M>(3)).second); });
            both("insert_or_assign", [](C& c, const Key& k) { return static_cast<long>(c.insert_or_assign(k, value<M>(3)).second); });
        } else both("emplace", [](C& c, const Key& k) { return static_cast<long>(c.emplace(k).second); });
        std::vector<C> full = both("insert", [](C& c, const Key& k) {
            if constexpr (is_map) return static_cast<long>(c.insert({k, value<typename C::mapped_type>(3)}).second);
            else return static_cast<long>(c.insert(k).second);
        });
        std::vector<C> copies;
        note("copy", time(all, [&] { copies = full; return static_cast<long>(copies[0].size()); }));
        note("clear", time(all, [&] { for (C& c : copies) c.clear(); return 0l; }));
        note("insert after clear", time(all, [&] {
            long total = 0;
            for (const auto& [i, k] : keys) {
                if constexpr (is_map) total += static_cast<long>(copies[i].try_emplace(k, value<typename C::mapped_type>(3)).second);
                else total += static_cast<long>(copies[i].insert(k).second);
            }
            return total;
        }));
        note("erase, then insert", time(all, [&] {
            long total = 0;
            for (const auto& [i, k] : shuffled) {
                total += static_cast<long>(full[i].erase(k));
                if constexpr (is_map) full[i].try_emplace(k, value<typename C::mapped_type>(4));
                else full[i].insert(k);
            }
            return total;
        }));
        note("erase", time(all, [&] {
            long total = 0;
            for (const auto& [i, k] : shuffled) total += static_cast<long>(full[i].erase(k));
            return total;
        }));
    }
    for (auto& [operation, t] : times) {
        std::nth_element(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(t.size() / 2), t.end());
        std::printf("%s,%zu,\"%s\",%.3f\n", kind, n, operation.c_str(), t[t.size() / 2]);
    }
    std::fflush(stdout);
}

template<template<class...> class Set, template<class...> class Map>
bool choose(const char* kind, std::size_t n, int rounds) {
    const std::string_view w = kind;
    const auto integer = [](auto& random) { return static_cast<long>(random()); };
    if (w == "long") run<Map<long, long>>(kind, n, rounds, integer);
    else if (w == "point") run<Map<long, point>>(kind, n, rounds, integer);
    else if (w == "counter") run<Map<long, counter>>(kind, n, rounds, integer);
    else if (w == "owner") run<Map<long, owner>>(kind, n, rounds, integer);
    else if (w == "text") run<Map<std::string, long>>(kind, n, rounds, [](auto& random) {
        std::string s(20 + random() % 41, ' ');
        for (char& c : s) c = static_cast<char>('a' + random() % 26);
        return s;
    });
    else if (w == "point-set") run<Set<point, point_hash>>(kind, n, rounds, [](auto& random) { return point{static_cast<int>(random()), static_cast<int>(random())}; });
    else if (w == "shared") run<Map<long, shared>>(kind, n, rounds, integer);
    else if (w == "shared-set") run<Set<shared>>(kind, n, rounds, [](auto& random) { return std::make_shared<long>(static_cast<long>(random())); });
    else return false;
    return true;
}

} // namespace

int main(int argc, char** argv) {
    bool good = argc > 4;
    for (int i = 4; good && i < argc; ++i) {
        const std::string_view container = argv[1];
        const auto n = static_cast<std::size_t>(std::atol(argv[i]));
        if (container == "std") good = choose<std::unordered_set, std::unordered_map>(argv[2], n, std::atoi(argv[3]));
        else good = container == "unordered" && choose<vibes::unordered_set, vibes::unordered_map>(argv[2], n, std::atoi(argv[3]));
    }
    if (!good) std::fprintf(stderr, "usage: changes <std|unordered> <long|text|point|counter|owner|shared|point-set|shared-set> <rounds> <elements>...\n");
    return !good;
}
