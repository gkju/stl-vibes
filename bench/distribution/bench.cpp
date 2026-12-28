// Times one container on one shape of keys and one size, and prints CSV rows.
//   bench TYPE KEY SHAPE N [RECORDED]
// The fitted types get their distribution from other keys of the shape RECORDED. Without
// it that is SHAPE, except for "moved", where it comes from keys of half the range below.
// The shape mix30 has 30% of its keys in clusters and the rest uniform.
#include "../../tools/profile/measured.hpp"

#include <vibes/fast_unordered.hpp>
#include <vibes/fastset.hpp>
#include <vibes/set.hpp>
#ifdef CURVES // See curves/README.md.
#include "curves/baselines.hpp"
#include "curves/mappings.hpp"
#endif

#ifndef NO_EASTL
#include <EASTL/set.h>
#endif

#include <malloc.h>
#ifdef _WIN32
#define malloc_usable_size _msize
#endif

#include <algorithm>
#include <chrono>
#include <cmath>
#include <random>
#include <string>
#include <string_view>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

namespace { long heap = 0; }
void* operator new(std::size_t n) {
    void* p = std::malloc(n);
    if (!p) throw std::bad_alloc();
    heap += static_cast<long>(malloc_usable_size(p) + 8);
    return p;
}
void operator delete(void* p) noexcept {
    if (p) heap -= static_cast<long>(malloc_usable_size(p) + 8);
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept { ::operator delete(p); }
void operator delete[](void* p) noexcept { ::operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { ::operator delete(p); }
void* operator new[](std::size_t n, const char*, int, unsigned, const char*, int) { return ::operator new(n); }
void* operator new[](std::size_t n, std::size_t, std::size_t, const char*, int, unsigned, const char*, int) { return ::operator new(n); }

namespace {
using u64 = std::uint64_t;
using u32 = std::uint32_t;

double now() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
template<class T> void keep(T v) { asm volatile("" : : "r"(v)); }

// Keys of a shape for a set of n. All values are below 2^32 and doubles use the same ones,
// scaled to [0, 1).
template<class K>
struct source {
    std::string_view shape;
    std::size_t n;
    std::mt19937_64 rng;
    u64 turn = 0;
    std::vector<u64> centres;
    u64 share = 0; // Percent, for a mix.

    source(std::string_view s, std::size_t n_, u64 seed) : shape(s), n(n_), rng(seed) {
        if (shape.starts_with("mix")) share = static_cast<u64>(std::atoi(std::string(shape.substr(3)).c_str()));
        std::mt19937_64 fixed(99); // Clusters stay where they are when the seed changes.
        for (std::size_t i = 0; i < std::max<std::size_t>(4, n / 256); ++i) centres.push_back(fixed() >> 32);
    }
    double unit() { return static_cast<double>(rng() >> 11) * 0x1p-53; }
    double value() {
        constexpr double top = 4294967295.0;
        if (shape == "uniform") return unit() * top;
        if (shape == "moved") return (0.5 + unit() / 2) * top;
        if (shape == "dense") return std::floor(unit() * 4 * static_cast<double>(n));
        if (shape == "bell") return std::clamp(0.5 + 0.08 * std::normal_distribution<double>()(rng), 0.0, 1.0) * top;
        if (shape == "skewed") return std::pow(2.0, 8 + 24 * unit() * unit()) - 1; // Half of all keys are in the lowest thousandth.
        if (shape.starts_with("mix")) return rng() % 100 < share ? static_cast<double>(centres[rng() % centres.size()]) + std::floor(unit() * 1000) : unit() * top;
        if (shape == "clustered") return static_cast<double>(centres[rng() % centres.size()]) + std::floor(unit() * 1000);
        if (shape == "ascending") return static_cast<double>(++turn) * std::floor(top / (4 * static_cast<double>(n) + 4)) + std::floor(unit() * 4);
        if (shape == "lognormal") return std::min(top, 1e6 * std::exp(1.5 * std::normal_distribution<double>()(rng)));
        if (shape == "two_bells") return std::clamp((rng() % 4 ? 0.2 : 0.7) + 0.02 * std::normal_distribution<double>()(rng), 0.0, 1.0) * top;
        if (shape == "drifting") return (static_cast<double>(++turn) / static_cast<double>(n) + unit()) * top / 8; // A window that moves by its own width in n insertions.
        std::fprintf(stderr, "unknown shape\n");
        std::exit(2);
    }
    K operator()() {
        const double v = value();
        if constexpr (std::is_floating_point_v<K>) return static_cast<K>(v * 0x1p-32 + unit() * 0x1p-40);
        else if constexpr (sizeof(K) == 8) return shape == "dense" ? static_cast<K>(v) : static_cast<K>(v * 4294967296.0) + static_cast<K>(rng() >> 33);
        else return static_cast<K>(static_cast<u64>(v));
    }
};

template<class S> constexpr bool ordered = requires(S s, typename S::key_type k) { s.lower_bound(k); };
template<class S> constexpr bool iterators = requires(S s) { s.begin(); };

template<class S, class K>
u64 lower(const S& s, const K& k) {
    const auto at = s.lower_bound(k);
    if constexpr (iterators<S>) return at != s.end() ? static_cast<u64>(*at) : 0;
    else return at ? static_cast<u64>(*at) : 0;
}
template<class S, class K>
bool has(const S& s, const K& k) {
    if constexpr (requires { s.contains(k); }) return s.contains(k);
    else return s.count(k) != 0;
}
template<class S>
typename S::key_type smallest(const S& s) {
    if constexpr (iterators<S>) return *s.begin();
    else return *s.first();
}

template<class S, class K>
void run(const char* type, const char* key, std::string_view shape, std::size_t n, std::string_view recorded) {
    const auto row = [&](const char* op, double v) { std::printf("%s,%s,%.*s,%zu,%s,%.4g\n", type, key, static_cast<int>(shape.size()), shape.data(), n, op, v); };
    const std::size_t sets = std::max<std::size_t>(1, (std::size_t{1} << 16) / n), total = sets * n, probes = 1 << 18;
    { // What a profile of an earlier run would have found.
        const bool half = recorded == "moved";
        source<K> earlier(half ? "uniform" : recorded, n, 1);
        std::vector<u64> seen;
        for (std::size_t i = 0; i < std::max<std::size_t>(4096, std::min<std::size_t>(n, 1 << 18)); ++i) {
            const K k = half ? static_cast<K>(earlier() / 2) : earlier();
            seen.push_back(vibes::detail::order_code<K>::to(k));
        }
        std::sort(seen.begin(), seen.end());
        profile::fit f;
        f.lo = seen.front();
        f.hi = seen.back();
        for (std::size_t i = 0; i <= 32; ++i) f.knots[i] = seen[i * (seen.size() - 1) / 32];
        f.expected = n;
        profile::use<K>(f);
    }
    std::vector<source<K>> from;
    for (std::size_t s = 0; s < sets; ++s) from.emplace_back(shape, n, 1000 + s);
    std::vector<K> in(total), out(total), hits(probes), misses(probes);
    for (std::size_t i = 0; i < total; ++i) in[i] = from[i / n]();
    for (std::size_t i = 0; i < total; ++i) out[i] = from[i / n]();
    std::mt19937_64 rng(5);
    std::vector<u32> which(probes);
    for (std::size_t i = 0; i < probes; ++i) {
        const std::size_t at = rng() % total;
        which[i] = static_cast<u32>(at / n);
        hits[i] = in[at];
        misses[i] = out[at / n * n + rng() % n];
    }

    const long before = heap;
    std::vector<S> v(sets);
    double worst = 0, t = now();
    for (std::size_t i = 0; i < total; ++i) v[i / n].insert(in[i]);
    row("insert", (now() - t) / static_cast<double>(total));
    std::size_t live = 0;
    for (const S& s : v) live += s.size();
    row("bytes", static_cast<double>(heap - before) / static_cast<double>(live));
    if constexpr (requires { v[0].outside(); }) {
        std::size_t outside = 0;
        for (const S& s : v) outside += s.outside();
        row("share_outside", static_cast<double>(outside) / static_cast<double>(live));
    }
    const auto probe = [&](const char* op, const std::vector<K>& keys, auto f) {
        for (int warm = 0; warm < 2; ++warm) {
            u64 sum = 0;
            t = now();
            for (std::size_t i = 0; i < probes; ++i) sum += f(v[which[i]], keys[i]);
            keep(sum);
        }
        row(op, (now() - t) / static_cast<double>(probes));
    };
    probe("find_hit", hits, [](const S& s, const K& k) { return u64{has(s, k)}; });
    probe("find_other", misses, [](const S& s, const K& k) { return u64{has(s, k)}; });
    { // Each lookup waits for the answer of the one before.
        u64 last = 1;
        t = now();
        for (std::size_t i = 0; i < probes; ++i) {
            const std::size_t j = i ^ (last ^ 1); // The answer is always 1, which the compiler can't know.
            last = has(v[which[j]], hits[j]);
            asm volatile("" : "+r"(last));
        }
        row("find_waiting", (now() - t) / static_cast<double>(probes));
    }
    if constexpr (ordered<S>) {
        probe("lower_bound", misses, [](const S& s, const K& k) { return lower(s, k); });
        const auto walk = [](const S& s) {
            u64 sum = 0;
            if constexpr (requires { s.for_each([](const K&) {}); }) s.for_each([&](const K& k) { sum += static_cast<u64>(k); });
            else for (const K& k : s) sum += static_cast<u64>(k);
            return sum;
        };
        for (int warm = 0; warm < 2; ++warm) {
            t = now();
            for (const S& s : v) keep(walk(s));
        }
        row("walk_all", (now() - t) / static_cast<double>(live));
        if constexpr (iterators<S>) { // Per key, with the search for the start.
            u64 sum = 0;
            t = now();
            for (std::size_t i = 0; i < probes / 8; ++i) {
                const S& s = v[which[i]];
                auto at = s.lower_bound(misses[i]);
                for (int k = 0; k < 10 && at != s.end(); ++k, ++at) sum += static_cast<u64>(*at);
            }
            keep(sum);
            row("walk_10_keys", (now() - t) / static_cast<double>(probes / 8));
        }
    }
    if constexpr (requires { v[0].erase(in[0]); }) {
    // A new key comes and the oldest goes, at a constant size.
    t = now();
    for (std::size_t i = 0; i < total; ++i) {
        v[i / n].erase(in[i]);
        v[i / n].insert(out[i]);
    }
    row("replace", (now() - t) / static_cast<double>(2 * total));
    if constexpr (ordered<S>) { // As a queue: the smallest key goes and one a little larger than others comes.
        t = now();
        std::size_t count = 0;
        for (std::size_t s = 0; s < sets; ++s) for (std::size_t i = 0; i < std::min<std::size_t>(n, 1 << 18) && !v[s].empty(); ++i, count += 2) {
            const K k = smallest(v[s]);
            v[s].erase(k);
            v[s].insert(static_cast<K>(k + (in[s * n + i] / 4)));
        }
        row("queue", (now() - t) / static_cast<double>(count));
    }
    if (n >= 65536) { // The longest single insertion, among sets of this size only.
        S s;
        for (std::size_t i = 0; i < n; ++i) {
            const double a = now();
            s.insert(in[i]);
            worst = std::max(worst, now() - a);
        }
        row("longest_insert", worst);
    }
    }
}

template<class K>
bool pick(std::string_view type, const char* key, std::string_view shape, std::size_t n, std::string_view recorded) {
    namespace dist = vibes::dist;
    const char* t = type.data();
    if (type == "std") run<std::set<K>, K>(t, key, shape, n, recorded);
#ifndef NO_EASTL
    else if (type == "eastl") run<eastl::set<K>, K>(t, key, shape, n, recorded);
#endif
    else if (type == "vibes") run<vibes::set<K>, K>(t, key, shape, n, recorded);
    else if (type == "fast") run<vibes::fastset<K>, K>(t, key, shape, n, recorded);
    else if (type == "fastfast") run<vibes::fastfastset<K>, K>(t, key, shape, n, recorded);
    else if (type == "hash") run<vibes::fastfast_unordered_set<K>, K>(t, key, shape, n, recorded);
    else if (type == "uniform") run<vibes::distset<K>, K>(t, key, shape, n, recorded);
    else if (type == "uniform_fit") run<vibes::distset<K, profile::measured_uniform>, K>(t, key, shape, n, recorded);
    else if (type == "quantiles") run<vibes::distset<K, dist::quantiles<>>, K>(t, key, shape, n, recorded);
    else if (type == "pieces") run<vibes::distset<K, dist::pieces<>>, K>(t, key, shape, n, recorded);
    else if (type == "quantiles_fit") run<vibes::distset<K, profile::measured_quantiles>, K>(t, key, shape, n, recorded);
#ifdef CURVES
    else if (type == "cuts32") run<vibes::distset<K, dist::cuts<32>>, K>(t, key, shape, n, recorded);
    else if (type == "cuts1024") run<vibes::distset<K, dist::cuts<1024>>, K>(t, key, shape, n, recorded);
    else if (type == "lines") run<vibes::distset<K, dist::lines<>>, K>(t, key, shape, n, recorded);
    else if (type == "cells256") run<vibes::distset<K, dist::cells<256>>, K>(t, key, shape, n, recorded);
    else if (type == "log256") run<vibes::distset<K, dist::log_cells<256>>, K>(t, key, shape, n, recorded);
    else if (type == "curve") run<vibes::distset<K, dist::curve<>>, K>(t, key, shape, n, recorded);
    else if (type == "nodes") run<vibes::distset<K, dist::nodes<>>, K>(t, key, shape, n, recorded);
    else if (type == "alex") run<baselines::alex_set<K>, K>(t, key, shape, n, recorded);
    else if (type == "lipp") run<baselines::lipp_set<K>, K>(t, key, shape, n, recorded);
    else if (type == "pgm") run<baselines::pgm_dynamic<K>, K>(t, key, shape, n, recorded);
    else if (type == "pgm_static") run<baselines::pgm_static<K, 16>, K>(t, key, shape, n, recorded);
#endif
    else if constexpr (std::is_integral_v<K>) {
        if (type == "dense") run<vibes::distset<K, dist::dense<>>, K>(t, key, shape, n, recorded);
        else if (type == "dense_fit") run<vibes::distset<K, profile::measured_dense>, K>(t, key, shape, n, recorded);
        else return false;
    } else return false;
    return true;
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 5 && argc != 6) return std::fputs("usage: bench TYPE KEY SHAPE N [RECORDED]\n", stderr), 2;
    const std::string_view recorded = argv[argc - 1 - (argc == 5)];
    const std::string_view key = argv[2];
    const auto n = static_cast<std::size_t>(std::atoll(argv[4]));
    const bool ok = key == "u32" ? pick<u32>(argv[1], argv[2], argv[3], n, recorded) : key == "u64" ? pick<u64>(argv[1], argv[2], argv[3], n, recorded) : key == "f64" ? pick<double>(argv[1], argv[2], argv[3], n, recorded) : key == "f32" && pick<float>(argv[1], argv[2], argv[3], n, recorded);
    if (!ok) return std::fputs("unknown type or key\n", stderr), 2;
}
