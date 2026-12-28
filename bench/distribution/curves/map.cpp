// What the mapping from keys to buckets costs by itself, and how many keys it misplaces.
#include "mappings.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <random>
using u32 = std::uint32_t; using u64 = std::uint64_t;
template<class T> void keep(const T& v) { asm volatile("" : : "r,m"(v) : "memory"); }
template<class Bits> std::vector<Bits> make(const std::string& shape, std::size_t n) {
    std::mt19937_64 rng(5);
    const auto unit = [&] { return std::uniform_real_distribution<double>()(rng); };
    std::normal_distribution<double> bell;
    std::vector<double> centres(64); for (auto& c : centres) c = unit();
    std::vector<Bits> v;
    const double top = std::ldexp(1.0, sizeof(Bits) * 8 - 1);
    while (v.size() < n) {
        double x = shape == "uniform" ? unit() : shape == "bell" ? 0.5 + 0.08 * bell(rng) : shape == "lognormal" ? 2.3e-4 * std::exp(1.5 * bell(rng))
            : shape == "two_bells" ? (rng() % 4 ? 0.2 : 0.7) + 0.02 * bell(rng) : shape == "clustered" ? centres[rng() % 64] + 2e-7 * unit()
            : rng() % 10 ? unit() : 1e-7 * unit(); // mix10
        v.push_back(static_cast<Bits>(std::clamp(x, 0.0, 0.9999999) * top * 1.999));
    }
    std::sort(v.begin(), v.end()); v.erase(std::unique(v.begin(), v.end()), v.end());
    return v;
}
template<class Dist, class Bits> void one(const char* name, const std::string& shape, const std::vector<Bits>& v) {
    using code = vibes::detail::order_code<Bits>;
    using map = typename vibes::detail::places_for<Bits, Bits, code, Dist>::type;
    const std::size_t n = v.size(), buckets = (n * 2 + 8) / 9;
    std::allocator<std::byte> alloc;
    map m;
    double fit = 1e9;
    for (int r = 0; r < 20; ++r) {
        if (r) { if constexpr (requires { m.release(alloc); }) m.release(alloc); m = map{}; }
        const auto t = std::chrono::steady_clock::now();
        const auto all = [&](auto f) { for (const Bits k : v) f(k); };
        if constexpr (requires { m.cells_a_bucket(0); }) m.fit(alloc, v.front(), v.back(), n, buckets, 15, 0, all);
        else {
            Bits knots[map::samples];
            for (std::size_t i = 0; i < map::samples; ++i) knots[i] = v[i * (n - 1) / (map::samples - 1)];
            m.fit(alloc, knots, map::samples, buckets);
        }
        keep(m);
        fit = std::min(fit, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t).count());
    }
    std::size_t over = 0, in = 0, last = ~std::size_t{0};
    for (const Bits k : v) { const std::size_t b = m.place(k); if (b >= buckets) { std::printf("bad place\n"); std::exit(1); } in = b == last ? in + 1 : 1; last = b; over += in > 15; }
    std::vector<Bits> q(1 << 12); std::mt19937_64 rng(9); for (auto& k : q) k = v[rng() % n];
    double chained = 1e9, free = 1e9;
    for (int r = 0; r < 60; ++r) {
        auto t = std::chrono::steady_clock::now(); std::size_t s = 0;
        for (const Bits k : q) { s += m.place(k); keep(s); }
        free = std::min(free, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t).count());
        t = std::chrono::steady_clock::now(); s = 0;
        for (const Bits k : q) { std::size_t z = s; asm("and $0, %0" : "+r"(z)); s = m.place(static_cast<Bits>(k + z)); }
        keep(s);
        chained = std::min(chained, std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t).count());
    }
    std::printf("%zu,%s,%zu,%s,%.2f,%.2f,%.4f,%.2f\n", sizeof(Bits), shape.c_str(), n, name, free / q.size(), chained / q.size(), double(over) / n, fit / n);
    if constexpr (requires { m.release(alloc); }) m.release(alloc);
}
template<class Bits> void all(const std::string& shape, std::size_t n) {
    const auto v = make<Bits>(shape, n);
    using namespace vibes;
#define ONE(name, ...) one<__VA_ARGS__>(name, shape, v)
    ONE("uniform", dist::uniform<>); ONE("quantiles", dist::quantiles<>); ONE("curve", dist::curve<>); ONE("pieces", dist::pieces<>); ONE("cells256", dist::cells<256>); ONE("cells4096", dist::cells<4096>);
    ONE("log256", dist::log_cells<256>); ONE("nodes", dist::nodes<>); ONE("cuts32", dist::cuts<32>); ONE("cuts1024", dist::cuts<1024>); ONE("lines", dist::lines<>);
}
int main() {
    std::puts("key,shape,n,type,free,chained,misfits,fit");
    for (const char* s : {"uniform", "bell", "lognormal", "two_bells", "clustered", "mix10"}) for (const std::size_t n : {1024, 65536, 1048576}) { all<u32>(s, n); all<u64>(s, n); }
}
