// Lookups in one set or map with 1 to 100 keys, all in cache. bench.cpp covers
// large sets and many small ones. Prints CSV rows:
// key type, keys, order of the queries, operation, then ns for each container.
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <set>
#include <string>
#include <vector>

template<class F>
double ns(std::size_t n, F f) {
    double best = 1e9;
    for (int r = 0; r < 9; ++r) {
        const auto t = std::chrono::steady_clock::now();
        for (int i = 0; i < 24; ++i) f();
        best = std::min(best, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t).count() / 24 / static_cast<double>(n));
    }
    return best;
}
template<class T> void keep(const T& x) { asm volatile("" : : "g"(x) : "memory"); }

// Numbers, short names, names of more than 8 letters, and names whose first 8
// letters are all the same, which is what the prefixes in the tree are worst at.
struct ints { static constexpr const char* name = "int"; using key = int; static key make(int i) { return i * 7 + 3; } };
struct u64s { static constexpr const char* name = "u64"; using key = std::uint64_t; static key make(int i) { return static_cast<key>(i) * 0x9e3779b97f4a7c15; } };
struct chromosomes { static constexpr const char* name = "chr1"; using key = std::string; static key make(int i) { return "chr" + std::to_string(i + 1); } };
struct words { static constexpr const char* name = "12 letters"; using key = std::string; static key make(int i) { return std::to_string(100000 + i * 7919 % 900000) + "abcdef"; } };
struct paths { static constexpr const char* name = "same start"; using key = std::string; static key make(int i) { return "chromosome_" + std::to_string(i + 1); } };

// Column 3 is the fastfast containers, whose functions return something else.
template<class Set, class Map, class Keys, int Column>
void run(double (&out)[6][4], int n, const std::vector<typename Keys::key>& q, const std::vector<typename Keys::key>& gone) {
    Set s;
    Map m;
    for (int i = 0; i < n; ++i) {
        s.insert(Keys::make(2 * i));
        m[Keys::make(2 * i)] = i;
    }
    const auto count = q.size();
    out[0][Column] = ns(count, [&] { long sum = 0; for (const auto& k : q) sum += s.contains(k); keep(sum); });
    out[1][Column] = ns(count, [&] { long sum = 0; for (const auto& k : gone) sum += s.contains(k); keep(sum); });
    out[2][Column] = ns(count, [&] { long sum = 0; for (const auto& k : q) { if constexpr (Column < 3) sum += m.find(k)->second; else sum += *m.find(k); } keep(sum); });
    out[3][Column] = ns(count, [&] { long sum = 0; for (const auto& k : q) { auto p = s.lower_bound(k); if constexpr (Column < 3) sum += p != s.end(); else sum += p != nullptr; } keep(sum); });
    out[4][Column] = ns(count, [&] { long sum = 0; for (const auto& k : q) { if constexpr (Column < 3) sum += s.insert(k).second; else sum += s.insert(k); } keep(sum); });
    // The same with a key that was written just before, as when reading a file.
    typename Keys::key now{};
    out[5][Column] = ns(count, [&] { long sum = 0; for (const auto& k : q) { now = k; keep(&now); if constexpr (Column < 3) sum += s.insert(now).second; else sum += s.insert(now); } keep(sum); });
}
template<class Keys>
void table() {
    using K = typename Keys::key;
    for (int n : {1, 2, 3, 4, 6, 8, 16, 24, 100}) for (bool runs : {true, false}) {
        if (n == 1 && !runs) continue;
        std::vector<K> q, gone;
        std::uint64_t x = 88172645463325252;
        for (int i = 0; i < 4096; ++i) {
            x ^= x << 13; x ^= x >> 7; x ^= x << 17;
            const int k = static_cast<int>((runs ? static_cast<std::uint64_t>(i / 512) : x >> 20) % static_cast<std::uint64_t>(n));
            q.push_back(Keys::make(2 * k));
            gone.push_back(Keys::make(2 * k + 1));
        }
        double t[6][4] = {};
        run<std::set<K>, std::map<K, int>, Keys, 0>(t, n, q, gone);
        run<vibes::set<K>, vibes::map<K, int>, Keys, 1>(t, n, q, gone);
        run<vibes::fastset<K>, vibes::fastmap<K, int>, Keys, 2>(t, n, q, gone);
        run<vibes::fastfastset<K>, vibes::fastfastmap<K, int>, Keys, 3>(t, n, q, gone);
        constexpr const char* ops[] = {"contains_hit", "contains_miss", "map_find", "lower_bound", "insert_present", "insert_fresh"};
        for (int o = 0; o < 6; ++o) std::printf("%s,%d,%s,%s,%.2f,%.2f,%.2f,%.2f\n", Keys::name, n, runs ? "runs" : "random", ops[o], t[o][0], t[o][1], t[o][2], t[o][3]);
    }
}
int main() {
    std::puts("key,n,order,operation,std,vibes,fast,fastfast");
    table<ints>();
    table<u64s>();
    table<chromosomes>();
    table<words>();
    table<paths>();
}
