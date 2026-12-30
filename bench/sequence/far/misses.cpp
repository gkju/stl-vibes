// misses LABEL SIZES TYPES OPS KINDS: binary searches of random keys, in the cache and out of it.
// Kinds: L1, L2 (300 KB), random (768 MB, each array once, in random order), inorder (the same,
// one after the other with random gaps), repeat (512 searches again and again).
#include <vibes/algorithm.hpp>
#include <immintrin.h>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

using std::size_t;
static double now() {
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
template<class X> [[gnu::always_inline]] inline void keep(const X& x) { asm volatile("" : : "r,m"(x) : "memory"); }

template<class T> struct data { std::vector<T> v; std::vector<size_t> at; std::vector<T> key; };
template<class T> data<T> make(const std::string& kind, size_t n) {
    std::mt19937_64 r(n);
    const bool cold = kind == "random" || kind == "inorder";
    const size_t bytes = cold ? size_t{768} << 20 : kind == "L2" ? size_t{300} << 10 : 24000;
    const size_t gap = cold ? 256 : 64, each = n * sizeof(T) + gap;
    std::vector<size_t> at(std::clamp<size_t>(bytes / each, 1, 400000));
    size_t end = 16;
    for (auto& x : at) x = end, end += n + r() % (2 * gap / sizeof(T));
    data<T> d;
    d.v.resize(end + 16);
    for (auto p : at) { T x = 0; for (size_t j = 0; j < n; ++j) d.v[p + j] = x += static_cast<T>(1 + (r() & 0xffff) / (sizeof(T) == 4 && n > 60000 ? 64 : 1)); }
    if (kind == "random") std::shuffle(at.begin(), at.end(), r);
    const size_t m = cold ? std::min<size_t>(at.size(), 100000) : kind == "repeat" ? 512 : 100000;
    for (size_t i = 0; i < m; ++i) {
        d.at.push_back(cold ? at[i] : at[r() % at.size()]);
        d.key.push_back(static_cast<T>(d.v[d.at[i] + r() % n] + static_cast<T>(r() % 2)));
    }
    return d;
}
template<class T, class F> [[gnu::noinline]] double run(const data<T>& d, size_t n, const std::string& kind, F f) {
    const bool cold = kind == "random" || kind == "inorder";
    const size_t m = d.key.size(), times = kind == "repeat" ? 100 : 1;
    double best = 1e18;
    for (int round = 0; round < (cold ? 3 : 5); ++round) {
        if (cold) {
            for (size_t i = 0; i < m; ++i)
                for (size_t j = 0; j < n * sizeof(T) + 64; j += 64)
                    _mm_clflush(reinterpret_cast<const char*>(&d.v[d.at[i]]) + j);
            _mm_mfence();
        }
        const double start = now();
        for (size_t t = 0; t < times; ++t)
            for (size_t i = 0; i < m; ++i) { const T* a = &d.v[d.at[i]]; keep(f(a, a + n, d.key[i])); }
        best = std::min(best, (now() - start) / static_cast<double>(m * times));
    }
    return best;
}
static std::vector<std::string> list(const char* s) {
    std::vector<std::string> out(1);
    for (; *s; ++s) if (*s == ',') out.emplace_back(); else out.back() += *s;
    return out;
}
template<class T> void type(const char* label, const char* name, const std::vector<std::string>& sizes, const std::string& ops, const std::vector<std::string>& kinds) {
    for (auto& k : kinds) for (auto& s : sizes) {
        const size_t n = std::stoul(s);
        const auto d = make<T>(k, n);
        const auto row = [&](const char* op, auto host, auto ours) {
            if (ops.find(op) == std::string::npos) return;
            const double x = run(d, n, k, host), y = run(d, n, k, ours);
            std::printf("%s %s %s %s %s std %.2f\n%s %s %s %s %s ours %.2f\n", label, k.c_str(), name, op, s.c_str(), x, label, k.c_str(), name, op, s.c_str(), y);
            std::fflush(stdout);
        };
        using P = const T*;
        const auto sum = [](auto p) { return reinterpret_cast<std::uintptr_t>(p.first) + reinterpret_cast<std::uintptr_t>(p.second); };
        row("lower_bound", [](P a, P b, T x) { return std::lower_bound(a, b, x); }, [](P a, P b, T x) { return vibes::lower_bound(a, b, x); });
        row("upper_bound", [](P a, P b, T x) { return std::upper_bound(a, b, x); }, [](P a, P b, T x) { return vibes::upper_bound(a, b, x); });
        row("equal_range", [&](P a, P b, T x) { return sum(std::equal_range(a, b, x)); }, [&](P a, P b, T x) { return sum(vibes::equal_range(a, b, x)); });
    }
}
int main(int argc, char** v) {
    if (argc < 6) return 1;
    const auto sizes = list(v[2]), kinds = list(v[5]);
    for (auto& t : list(v[3])) {
        if (t == "u32") type<std::uint32_t>(v[1], "u32", sizes, v[4], kinds);
        if (t == "u64") type<std::uint64_t>(v[1], "u64", sizes, v[4], kinds);
        if (t == "f64") type<double>(v[1], "f64", sizes, v[4], kinds);
        if (t == "u16") type<std::uint16_t>(v[1], "u16", sizes, v[4], kinds);
    }
}
