// Times maps from strings to int, mostly with only a few strings, and prints
// CSV rows. few_strings.py runs the matrix. One process times one container:
//   few_strings std|unordered|fast|fastfast|own-std|own-unordered from-to:same all repeat rounds strings...
// The strings have from to "to" characters, and the first "same" ones are the
// same in all. "all" strings are divided among the maps. If repeat isn't 0, the
// same lookups come again after so many, in the same order.
//   own-std and own-unordered have keys of an own type with an own hash and ==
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
#include <utility>
#include <vector>

namespace {

// A type that the containers know nothing about, unlike std::string.
struct own {
    std::string text;
    friend bool operator==(const own& a, const own& b) { return a.text == b.text; }
};
struct own_hash {
    std::size_t operator()(const own& k) const { return std::hash<std::string>()(k.text); }
};

template<class Key>
using lookup = std::pair<std::size_t, Key>; // which map, and what to look for

template<class Key>
struct work {
    std::size_t strings, maps;
    std::vector<Key> keys; // those of the first map, then those of the second, ...
    std::vector<lookup<Key>> hits, misses, all;
};

volatile long sink;

using ticks = std::chrono::steady_clock;
template<class F>
[[gnu::noinline]] double time(std::size_t calls, F f) {
    const auto start = ticks::now();
    sink = f();
    return std::chrono::duration<double, std::nano>(ticks::now() - start).count() / static_cast<double>(calls);
}

template<class Map>
long sum(const Map& m) {
    long total = 0;
    if constexpr (requires { m.begin(); })
        for (auto&& e : m) total += e.second;
    else m.for_each([&](const auto&, int v) { total += v; });
    return total;
}

template<class Map>
std::vector<Map> filled(const work<typename Map::key_type>& w) {
    std::vector<Map> maps(w.maps);
    for (std::size_t i = 0; i < w.keys.size(); ++i) maps[i / w.strings].insert({w.keys[i], static_cast<int>(i)});
    return maps;
}

template<class Map>
void run(const char* what, const work<typename Map::key_type>& w, int rounds) {
    using key = typename Map::key_type;
    constexpr bool iterates = requires(const Map& m) { m.begin(); };
    const auto found = [](const Map& m, const auto& it) { if constexpr (iterates) return it != m.end(); else return static_cast<bool>(it); };
    const auto value = [](const auto& it) { if constexpr (iterates) return it->second; else return *it; };

    std::vector<std::pair<const char*, std::vector<double>>> times;
    const auto note = [&](const char* operation, double ns) {
        auto at = std::find_if(times.begin(), times.end(), [&](const auto& t) { return !std::strcmp(t.first, operation); });
        if (at == times.end()) at = times.insert(at, {operation, {}});
        at->second.push_back(ns);
    };
    const auto find_all = [&](const std::vector<Map>& maps, const std::vector<lookup<key>>& keys) {
        return time(keys.size(), [&] {
            long total = 0;
            for (const auto& [m, k] : keys) {
                auto it = maps[m].find(k);
                if (found(maps[m], it)) total += value(it);
            }
            return total;
        });
    };

    std::vector<Map> maps = filled<Map>(w);
    std::vector<Map> holes = maps; // without the string that was added first
    for (std::size_t m = 0; m < w.maps; ++m) holes[m].erase(w.keys[m * w.strings]);

    for (int round = 0; round < rounds; ++round) {
        note("find", find_all(maps, w.hits));
        note("find missing", find_all(maps, w.misses));
        note("contains", time(w.hits.size(), [&] {
            long n = 0;
            for (const auto& [m, k] : w.hits) n += maps[m].contains(k);
            return n;
        }));
        note("++map[key]", time(w.hits.size(), [&] {
            for (const auto& [m, k] : w.hits) ++maps[m][k];
            return 0l;
        }));
        note("emplace present", time(w.hits.size(), [&] {
            long n = 0;
            for (const auto& [m, k] : w.hits) {
                if constexpr (iterates) n += maps[m].emplace(k, 0).second;
                else n += maps[m].emplace(k, 0);
            }
            return n;
        }));
        note("find after erase", find_all(holes, w.hits));
        note("find missing after erase", find_all(holes, w.misses));
        note("walk", time(4 * w.keys.size(), [&] {
            long total = 0;
            for (int pass = 0; pass < 4; ++pass)
                for (const Map& m : maps) total += sum(m);
            return total;
        }));
        {
            std::vector<Map> copies;
            note("copy", time(w.keys.size(), [&] { copies = maps; return static_cast<long>(copies[0].size()); }));
            note("==", time(w.keys.size(), [&] {
                long n = 0;
                for (std::size_t m = 0; m < w.maps; ++m) n += copies[m] == maps[m];
                return n;
            }));
            note("erase and add", time(w.hits.size(), [&] {
                for (const auto& [m, k] : w.hits) copies[m].erase(k), copies[m].try_emplace(k, 1);
                return 0l;
            }));
        }
        {
            std::vector<Map> made(w.maps);
            note("insert", time(w.keys.size(), [&] {
                for (std::size_t i = 0; i < w.keys.size(); ++i) made[i / w.strings].insert({w.keys[i], static_cast<int>(i)});
                return 0l;
            }));
            note("erase", time(w.all.size(), [&] {
                for (const auto& [m, k] : w.all) made[m].erase(k);
                return 0l;
            }));
        }
        note("whole life", time(w.maps, [&] {
            long total = 0;
            for (std::size_t m = 0; m < w.maps; ++m) {
                Map x;
                for (std::size_t i = m * w.strings; i < (m + 1) * w.strings; ++i) x[w.keys[i]] = static_cast<int>(i);
                for (std::size_t i = m * w.strings; i < (m + 1) * w.strings; ++i) total += static_cast<long>(x.count(w.all[i].second));
                total += static_cast<long>(x.count(w.misses[m].second)) + sum(x);
            }
            return total;
        }));
    }
    for (auto& [operation, t] : times) {
        std::nth_element(t.begin(), t.begin() + static_cast<std::ptrdiff_t>(t.size() / 2), t.end());
        std::printf("%s,%zu,%s,%.2f\n", what, w.strings, operation, t[t.size() / 2]);
    }
    std::fflush(stdout);
}

// The same work with another type of key.
template<class Key>
work<Key> with(const work<std::string>& w) {
    const auto keys = [](const std::vector<lookup<std::string>>& from) {
        std::vector<lookup<Key>> to;
        for (const auto& [m, k] : from) to.push_back({m, Key{k}});
        return to;
    };
    work<Key> to{w.strings, w.maps, {}, keys(w.hits), keys(w.misses), keys(w.all)};
    for (const std::string& k : w.keys) to.keys.push_back(Key{k});
    return to;
}

} // namespace

int main(int argc, char** argv) {
    int from, to, same;
    if (argc < 7 || std::sscanf(argv[2], "%d-%d:%d", &from, &to, &same) != 3) return std::fputs("see the first lines of few_strings.cpp\n", stderr), 1;
    const std::string_view container = argv[1];
    const auto number = [&](int i) { return static_cast<std::size_t>(std::atoll(argv[i])); };
    const std::size_t all = number(3), repeat = number(4), lookups = 12000;
    for (int a = 6; a < argc; ++a) {
        work<std::string> w;
        w.strings = number(a), w.maps = std::max<std::size_t>(1, all / w.strings);
        std::mt19937_64 random(w.strings + 17);
        std::unordered_set<std::string> seen;
        const auto fresh = [&] {
            for (;;) {
                std::string s(static_cast<std::size_t>(same), 'p');
                const auto length = static_cast<std::size_t>(from) + random() % static_cast<std::size_t>(to - from + 1);
                while (s.size() < length) s += "abcdefghijklmnopqrstuvwxyz0123456789"[random() % 36];
                if (seen.insert(s).second) return s;
            }
        };
        for (std::size_t i = 0; i < w.maps * w.strings; ++i) w.keys.push_back(fresh()), w.all.push_back({i / w.strings, w.keys[i]});
        for (std::size_t m = 0; m < w.maps; ++m) std::shuffle(w.all.begin() + static_cast<std::ptrdiff_t>(m * w.strings), w.all.begin() + static_cast<std::ptrdiff_t>((m + 1) * w.strings), random);
        for (std::size_t i = 0; i < lookups; ++i) {
            const std::size_t k = random() % w.keys.size();
            w.hits.push_back(repeat && i >= repeat ? w.hits[i - repeat] : lookup<std::string>(k / w.strings, w.keys[k]));
            w.misses.push_back(repeat && i >= repeat ? w.misses[i - repeat] : lookup<std::string>(random() % w.maps, fresh()));
        }
        const int rounds = std::atoi(argv[5]);
        if (container == "std") run<std::unordered_map<std::string, int>>(argv[2], w, rounds);
        else if (container == "unordered") run<vibes::unordered_map<std::string, int>>(argv[2], w, rounds);
        else if (container == "fast") run<vibes::fast_unordered_map<std::string, int>>(argv[2], w, rounds);
        else if (container == "fastfast") run<vibes::fastfast_unordered_map<std::string, int>>(argv[2], w, rounds);
        else if (container == "own-std") run<std::unordered_map<own, int, own_hash>>(argv[2], with<own>(w), rounds);
        else if (container == "own-unordered") run<vibes::unordered_map<own, int, own_hash>>(argv[2], with<own>(w), rounds);
        else return std::fputs("unknown container\n", stderr), 1;
    }
}
