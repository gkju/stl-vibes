// Changes whose answer nobody needs, and what lookups and size() cost in between.
//   writes impl type n             nanoseconds per call
//   writes impl type n latency     each call on its own, as percentiles
// It prints CSV rows. bench/ordered/writes.py runs the matrix.
#include <vibes/fastbuffer.hpp>

#include <EASTL/map.h>
#include <EASTL/set.h>

#include <x86intrin.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// EASTL's default allocator calls these two overloads. The program provides them.
void* operator new[](std::size_t n, const char*, int, unsigned, const char*, int) { return ::operator new[](n); }
void* operator new[](std::size_t n, std::size_t, std::size_t, const char*, int, unsigned, const char*, int) { return ::operator new[](n); }

namespace {

using payload = std::uint64_t; // What maps hold.

// The compiler may know neither the key nor the answer.
template<class K> K hide(K k) { asm volatile("" : "+r"(k)); return k; }
template<class T> void use(T v) { asm volatile("" : : "r"(v)); }

template<class S> constexpr bool is_map = requires { typename S::mapped_type; } || requires(S s, typename S::key_type k) { s.try_emplace(k, payload{}); };
template<class S> constexpr bool waits = requires(S s) { s.settle(); };

// insert() and erase() say whether they changed something. put() and drop() need not.
template<class S, class K>
bool insert(S& s, K k) {
    k = hide(k);
    bool added;
    if constexpr (is_map<S> && requires { s.begin(); }) added = s.insert(typename S::value_type(k, k)).second;
    else if constexpr (is_map<S>) added = s.try_emplace(k, k);
    else if constexpr (requires { s.begin(); }) added = s.insert(k).second;
    else added = s.insert(k);
    use(added);
    return added;
}
template<class S, class K> bool erase(S& s, K k) { const bool r = s.erase(hide(k)) != 0; use(r); return r; }
template<class S, class K>
void put(S& s, K k) {
    if constexpr (!waits<S>) insert(s, k);
    else if constexpr (is_map<S>) s.only_insert(hide(k), k);
    else s.only_insert(hide(k));
}
template<class S, class K> void drop(S& s, K k) { if constexpr (waits<S>) s.only_erase(hide(k)); else erase(s, k); }
template<class S, class K>
void look(const S& s, K k) {
    if constexpr (requires { s.contains(k); }) use(s.contains(hide(k)));
    else use(s.count(hide(k)) != 0);
}
template<class S, class K>
void walk(const S& s, K lo, K hi) {
    std::uint64_t sum = 0;
    lo = hide(lo), hi = hide(hi);
    if constexpr (requires { s.end(); }) {
        for (auto it = s.lower_bound(lo), end = s.lower_bound(hi); it != end; ++it) if constexpr (is_map<S>) sum += it->second; else sum += *it;
    } else if constexpr (is_map<S>) s.for_each(lo, hi, [&](K, payload v) { sum += v; });
    else s.for_each(lo, hi, [&](K k) { sum += k; });
    use(sum);
}

double now() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

enum what : std::uint8_t { adds, removes, looks, sizes, walks };

template<class K, class Set>
struct bench {
    struct call { K k, hi; what w; };

    const char *impl, *type;
    std::size_t n;
    std::mt19937_64 rng{42};
    std::vector<K> pool; // 2n different keys, of which the first n are in the set.

    void row(const std::string& op, double v) const { std::printf("%s,%s,%zu,%s,%.4f\n", impl, type, n, op.c_str(), v); }
    template<class F>
    void time(const std::string& op, std::size_t count, F f) {
        const double start = now();
        f();
        row(op, (now() - start) / static_cast<double>(count));
    }
    void make_pool() {
        while (pool.size() < 2 * n) {
            for (std::size_t i = 0, more = 2 * n - pool.size() + 16; i < more; ++i) pool.push_back(static_cast<K>(rng()));
            std::sort(pool.begin(), pool.end());
            pool.erase(std::unique(pool.begin(), pool.end()), pool.end());
        }
        std::shuffle(pool.begin(), pool.end(), rng);
        pool.resize(2 * n);
    }
    // Calls that keep the size about the same, so many in a hundred of which are others.
    // Half of the lookups find their key.
    std::vector<call> calls(std::size_t count, double percent, what other) {
        std::vector<call> v;
        const auto width = static_cast<K>(static_cast<K>(~K{0}) / n * 10); // About 10 keys.
        while (v.size() < count) {
            if (std::uniform_real_distribution<>(0, 100)(rng) < percent) {
                const K k = pool[rng() % (2 * n)];
                v.push_back({k, static_cast<K>(k + width) < k ? static_cast<K>(~K{0}) : static_cast<K>(k + width), other});
                continue;
            }
            K &in = pool[rng() % n], &out = pool[n + rng() % n];
            v.push_back({out, out, adds});
            v.push_back({in, in, removes});
            std::swap(in, out);
        }
        return v;
    }
    static void play(Set& s, const call& c) {
        switch (c.w) {
        case adds: return put(s, c.k);
        case removes: return drop(s, c.k);
        case looks: return look(s, c.k);
        case sizes: return use(s.size());
        case walks: return walk(s, c.k, c.hi);
        }
    }
    void mix(Set& s, const std::string& op, double percent, what other) {
        const auto v = calls(n > 1 << 20 ? 1 << 22 : 1 << 20, percent, other);
        time(op, v.size(), [&] { for (const call& c : v) play(s, c); });
    }
    template<class Add>
    void fill(const char* op, const std::vector<K>& keys, Add add) {
        const std::size_t rounds = std::max<std::size_t>(1, (1 << 20) / n);
        for (int warm = n > 1 << 20; warm < 2; ++warm) { // The first time only wakes the allocator up.
            double spent = 0;
            for (std::size_t r = 0; r < rounds; ++r) {
                const double start = now();
                Set s;
                for (std::size_t i = 0; i < n; ++i) add(s, keys[i]);
                use(s.size()); // All must be in.
                spent += now() - start;
            }
            if (warm) row(op, spent / static_cast<double>(rounds * n));
        }
    }

    void throughput() {
        const auto only = [](Set& s, K k) { put(s, k); };
        const auto answer = [](Set& s, K k) { insert(s, k); };
        fill("only_insert", pool, only);
        fill("insert", pool, answer);
        {
            std::vector<K> sorted(pool.begin(), pool.begin() + static_cast<std::ptrdiff_t>(n));
            std::sort(sorted.begin(), sorted.end());
            fill("only_insert_ascending", sorted, only);
        }
        Set s;
        for (std::size_t i = 0; i < n; ++i) put(s, pool[i]);
        mix(s, "only_change", 0, looks);
        mix(s, "10%_contains", 10, looks);
        mix(s, "50%_contains", 50, looks);
        mix(s, "90%_contains", 90, looks);
        mix(s, "1%_size", 1, sizes);
        mix(s, "10%_size", 10, sizes);
        mix(s, "1%_walks", 1, walks);
        mix(s, "10%_walks", 10, walks);
        mix(s, "50%_walks", 50, walks);
        for (int i = 0; i < 64; ++i) play(s, {pool[static_cast<std::size_t>(i) % n], 0, i % 2 ? adds : removes}); // Now it holds all it can.
        for (std::size_t i = 0; i < 64; ++i) put(s, pool[i % n]);
        for (const char* state : {"_waiting", ""}) {
            std::vector<K> hit(1 << 20), miss(1 << 20);
            for (K& k : hit) k = pool[rng() % n];
            for (K& k : miss) k = pool[n + rng() % n];
            time(std::string("contains_hit") + state, hit.size(), [&] { for (K k : hit) look(s, k); });
            time(std::string("contains_miss") + state, miss.size(), [&] { for (K k : miss) look(s, k); });
            use(s.size());
        }
        const auto v = calls(n > 1 << 20 ? 1 << 22 : 1 << 20, 0, looks);
        time("change_with_answer", v.size(), [&] { for (const call& c : v) c.w == adds ? insert(s, c.k) : erase(s, c.k); });
    }

    // Time every call by itself, in several identical runs, and keep the fastest time of
    // each call. That removes interrupts, which hit another call each time, but keeps
    // what the set itself does.
    void latency() {
        const auto first = pool;
        const auto changes = calls(1 << 20, 0, looks), reads = calls(1 << 19, 100, looks), counts = calls(1 << 18, 5, sizes);
        const std::size_t fills = std::min<std::size_t>(n, 1 << 22); // The last ones, when the set is large.
        std::vector<float> fill(fills, 1e9f), change(changes.size(), 1e9f), read(reads.size(), 1e9f), count(counts.size(), 1e9f);
        unsigned aux;
        const double t0 = now();
        const std::uint64_t c0 = __rdtsc();
        while (now() - t0 < 5e7) {}
        const double ns = (now() - t0) / static_cast<double>(__rdtsc() - c0);
        const auto clock = [&](float& best, auto f) {
            _mm_lfence();
            const std::uint64_t a = __rdtsc();
            _mm_lfence();
            f();
            const std::uint64_t b = __rdtscp(&aux);
            _mm_lfence();
            best = std::min(best, static_cast<float>(static_cast<double>(b - a) * ns));
        };
        float empty = 1e9f;
        for (int i = 0; i < 100000; ++i) clock(empty, [] {});
        for (int t = 0; t < 5; ++t) {
            Set s;
            for (std::size_t i = 0; i < n - fills; ++i) put(s, first[i]);
            for (std::size_t i = 0; i < fills; ++i) clock(fill[i], [&] { put(s, first[n - fills + i]); });
            for (std::size_t i = 0; i < changes.size(); ++i) clock(change[i], [&] { play(s, changes[i]); });
            for (std::size_t i = 0; i < reads.size(); ++i) clock(read[i], [&] { play(s, reads[i]); });
            for (std::size_t i = 0; i < counts.size(); ++i) clock(count[i], [&] { play(s, counts[i]); });
        }
        std::vector<float> size;
        for (std::size_t i = 0; i < counts.size(); ++i) if (counts[i].w == sizes) size.push_back(count[i]);
        const auto report = [&](const std::string& op, std::vector<float>& v) {
            std::sort(v.begin(), v.end());
            const auto at = [&](double part) { return v[std::min(v.size() - 1, static_cast<std::size_t>(part * static_cast<double>(v.size())))] - empty; };
            for (const auto& [name, part] : {std::pair{"_p50", 0.5}, {"_p99", 0.99}, {"_p99.9", 0.999}, {"_max", 1.0}}) row(op + name, at(part));
        };
        report("insert", fill);
        report("change", change);
        report("contains", read);
        report("size", size);
    }
};

template<class K, class S>
int go(char** argv, bool latency) {
    bench<K, S> b{argv[1], argv[2], std::strtoull(argv[3], nullptr, 10), std::mt19937_64(42), {}};
    b.make_pool();
    if (latency) b.latency();
    else b.throughput();
    return 0;
}
template<class K>
int sets(char** argv, bool latency) {
    const std::string_view impl = argv[1];
    if (impl == "std") return go<K, std::set<K>>(argv, latency);
    if (impl == "eastl") return go<K, eastl::set<K>>(argv, latency);
    if (impl == "fastfast") return go<K, vibes::fastfastset<K>>(argv, latency);
    if (impl == "fastwrite") return go<K, vibes::fastwriteset<K>>(argv, latency);
    if (impl == "fastbuffer") return go<K, vibes::fastbufferset<K>>(argv, latency);
    return 2;
}
template<class K>
int maps(char** argv, bool latency) {
    const std::string_view impl = argv[1];
    if (impl == "std") return go<K, std::map<K, payload>>(argv, latency);
    if (impl == "eastl") return go<K, eastl::map<K, payload>>(argv, latency);
    if (impl == "fastfast") return go<K, vibes::fastfastmap<K, payload>>(argv, latency);
    if (impl == "fastwrite") return go<K, vibes::fastwritemap<K, payload>>(argv, latency);
    if (impl == "fastbuffer") return go<K, vibes::fastbuffermap<K, payload>>(argv, latency);
    return 2;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 4) return std::fprintf(stderr, "usage: %s impl type n [latency]\n", argv[0]), 2;
    const std::string_view type = argv[2];
    if (type == "u32") return sets<std::uint32_t>(argv, argc > 4);
    if (type == "u64") return sets<std::uint64_t>(argv, argc > 4);
    if (type == "map_u32") return maps<std::uint32_t>(argv, argc > 4);
    return 2;
}
