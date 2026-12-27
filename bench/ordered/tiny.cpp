// Many sets and maps with 0 to 64 elements each, as in programs that keep a tiny
// map in every object. bench.cpp covers large ones. Prints CSV rows:
// container, elements, operation, implementation, ns per container (or bytes).
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <map>
#include <memory>
#include <new>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// What malloc really takes, with its own 8 bytes for each block.
static long live = 0;
void* operator new(std::size_t n) {
    void* p = std::malloc(n);
    if (!p) throw std::bad_alloc();
    live += static_cast<long>(malloc_usable_size(p)) + 8;
    return p;
}
void operator delete(void* p) noexcept {
    if (p) live -= static_cast<long>(malloc_usable_size(p)) + 8;
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }

template<class T> void keep(const T& x) { asm volatile("" : : "g"(x) : "memory"); }

// Like the expressions of a computer algebra system: counted pointers, ordered by
// a hash behind the pointer and then by content.
struct node { std::uint64_t hash; int content; };
using shared = std::shared_ptr<const node>;
struct by_node {
    bool operator()(const shared& a, const shared& b) const {
        if (a->hash != b->hash) return a->hash < b->hash;
        return a != b && a->content < b->content;
    }
};
template<class K>
K make(std::uint64_t i) {
    const std::uint64_t h = (i + 1) * 0x9e3779b97f4a7c15;
    if constexpr (std::is_same_v<K, std::string>) return std::to_string(h % 1000003);
    else if constexpr (std::is_same_v<K, shared>) return std::make_shared<const node>(node{h >> 20, static_cast<int>(i)});
    else return static_cast<K>(h >> 33);
}

constexpr int containers = 512;
template<class F>
double best(F f) {
    double b = 1e18;
    for (int r = 0; r < 25; ++r) b = std::min(b, f());
    return b / containers;
}
template<class F>
double timed(F f) {
    const auto t = std::chrono::steady_clock::now();
    f();
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t).count();
}

template<class C, class K>
void run(const char* kind, const char* impl, int n, std::vector<K> keys, const std::vector<K>& gone) {
    const auto fill = [&](C& c, int which) {
        for (int i = 0; i < n; ++i) {
            const K& k = keys[static_cast<std::size_t>(which * n + i)];
            if constexpr (requires { typename C::mapped_type; }) c[k] = i;
            else c.insert(k);
        }
    };
    const auto row = [&](const char* op, double v) { std::printf("%s,%d,%s,%s,%.4g\n", kind, n, op, impl, v); };
    const auto pool = std::make_unique<std::optional<C>[]>(containers);
    const auto other = std::make_unique<std::optional<C>[]>(containers);
    const auto each = [&](auto f) { for (int i = 0; i < containers; ++i) f(i); };
    // Every round has other keys in each container and asks in another order.
    // Branch predictors can learn thousands of repeated outcomes by heart.
    std::mt19937_64 random(1);
    const auto mix = [&] { std::shuffle(keys.begin(), keys.end(), random); };
    std::vector<std::pair<int, int>> asked(8 * containers);
    const auto choose = [&] {
        for (auto& [c, k] : asked) {
            const std::uint64_t x = random();
            c = static_cast<int>(x >> 40) % containers;
            k = static_cast<int>((x & 0xffffff) % static_cast<unsigned>(std::max(n, 1)));
        }
    };
    {
        const long before = live;
        each([&](int i) { pool[i].emplace(); fill(*pool[i], i); });
        row("bytes", static_cast<double>(live - before) / containers + sizeof(C));
        each([&](int i) { other[i].emplace(*pool[i]); });
        row("bytes_copy", static_cast<double>(live - before) / containers + 2 * sizeof(C) - (static_cast<double>(live - before) / containers + sizeof(C)) / 2);
        each([&](int i) { pool[i].reset(); other[i].reset(); });
    }
    double t[4];
    std::fill(t, t + 4, 1e18);
    for (int r = 0; r < 25; ++r) {
        mix();
        t[0] = std::min(t[0], timed([&] { each([&](int i) { pool[i].emplace(); fill(*pool[i], i); }); }));
        t[1] = std::min(t[1], timed([&] { each([&](int i) { other[i].emplace(*pool[i]); }); }));
        t[2] = std::min(t[2], timed([&] { each([&](int i) { other[i].reset(); }); }));
        t[3] = std::min(t[3], timed([&] { each([&](int i) { for (int j = 0; j < n; ++j) pool[i]->erase(keys[static_cast<std::size_t>(i * n + j)]); }); }));
        each([&](int i) { pool[i].reset(); });
    }
    row("fill", t[0] / containers);
    row("copy", t[1] / containers);
    row("destroy", t[2] / containers);
    if (n) row("erase_all", t[3] / containers);
    row("fill_destroy", best([&] { mix(); return timed([&] { each([&](int i) { C c; fill(c, i); keep(&c); }); }); }));
    each([&](int i) { pool[i].emplace(); fill(*pool[i], i); });
    const auto ask = [&](const std::vector<K>& from) {
        return best([&] { choose(); return timed([&] {
            long sum = 0;
            for (const auto& [c, k] : asked) sum += pool[c]->contains(from[static_cast<std::size_t>(c * n + k)]);
            keep(sum);
        }); }) / 8;
    };
    if (n) row("find_hit", ask(keys));
    row("find_miss", ask(gone));
    row("iterate", best([&] { return timed([&] {
        long sum = 0;
        for (int i = 0; i < containers; ++i) {
            if constexpr (requires { pool[i]->begin(); }) for (auto it = pool[i]->begin(); it != pool[i]->end(); ++it) { auto&& v = *it; keep(&v); ++sum; }
            else pool[i]->for_each([&](const auto& k, const auto&...) { keep(&k); ++sum; });
        }
        keep(sum);
    }); }));
}

template<class K, class C>
void table(const char* kind, bool rest, const std::vector<int>& sizes) {
    for (int n : sizes) {
        std::vector<K> keys, gone;
        for (int i = 0; i < containers * std::max(n, 1); ++i) {
            keys.push_back(make<K>(static_cast<std::uint64_t>(2 * i)));
            gone.push_back(make<K>(static_cast<std::uint64_t>(2 * i + 1)));
        }
        const std::string set = std::string("set<") + kind + ">", map = std::string("map<") + kind + ",int>";
        if (rest) {
            run<std::set<K, C>>(set.c_str(), "std", n, keys, gone);
            run<std::map<K, int, C>>(map.c_str(), "std", n, keys, gone);
        }
        run<vibes::set<K, C>>(set.c_str(), "vibes", n, keys, gone);
        run<vibes::map<K, int, C>>(map.c_str(), "vibes", n, keys, gone);
        run<vibes::fastset<K, C>>(set.c_str(), "fast", n, keys, gone);
        run<vibes::fastmap<K, int, C>>(map.c_str(), "fast", n, keys, gone);
        run<vibes::fastfastset<K, C>>(set.c_str(), "fastfast", n, keys, gone);
        run<vibes::fastfastmap<K, int, C>>(map.c_str(), "fastfast", n, keys, gone);
    }
}

// Arguments: "std" to include the standard containers, then sizes.
int main(int argc, char** argv) {
    const bool rest = argc > 1 && std::string_view(argv[1]) == "std";
    std::vector<int> sizes;
    for (int i = 1 + rest; i < argc; ++i) sizes.push_back(std::atoi(argv[i]));
    if (sizes.empty()) sizes = {0, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 64};
    table<int, std::less<int>>("int", rest, sizes);
    table<std::uint64_t, std::less<std::uint64_t>>("u64", rest, sizes);
    table<std::string, std::less<std::string>>("string", rest, sizes);
    table<shared, by_node>("shared", rest, sizes);
}
