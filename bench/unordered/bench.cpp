// One process times one container, key type and size, and prints CSV rows.
// run.py runs the matrix and compares the implementations.
#include <vibes/fast_unordered.hpp>
#include <vibes/unordered.hpp>

#include <EASTL/hash_map.h>
#include <EASTL/hash_set.h>

#include <malloc.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <numeric>
#include <random>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

namespace {
bool counting_bytes = false;
long heap_bytes = 0;
}
void* operator new(std::size_t n) {
    void* p = std::malloc(n);
    if (!p) throw std::bad_alloc();
    if (counting_bytes) [[unlikely]] heap_bytes += static_cast<long>(malloc_usable_size(p) + 8);
    return p;
}
void operator delete(void* p) noexcept {
    if (counting_bytes && p) [[unlikely]] heap_bytes -= static_cast<long>(malloc_usable_size(p) + 8);
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept { ::operator delete(p); }
// EASTL's default allocator calls these two overloads. The program provides them.
void* operator new[](std::size_t n, const char*, int, unsigned, const char*, int) { return ::operator new(n); }
void* operator new[](std::size_t n, std::size_t, std::size_t, const char*, int, unsigned, const char*, int) { return ::operator new(n); }
void operator delete[](void* p) noexcept { ::operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { ::operator delete(p); }

namespace {

// The splitmix64 and MurmurHash3 finalisers. Both are bijections, so distinct i
// give distinct keys.
std::uint64_t scramble(std::uint64_t i) {
    i = (i + 1) * 0x9e3779b97f4a7c15ull;
    i = (i ^ i >> 30) * 0xbf58476d1ce4e5b9ull;
    i = (i ^ i >> 27) * 0x94d049bb133111ebull;
    return i ^ i >> 31;
}
std::uint32_t scramble32(std::uint32_t i) {
    i = (i ^ i >> 16) * 0x85ebca6bu;
    i = (i ^ i >> 13) * 0xc2b2ae35u;
    return i ^ i >> 16;
}

enum class kind { u32, u64, u64_counting, text, long_text };

template<kind T>
auto make(std::uint32_t i) {
    if constexpr (T == kind::u32) return scramble32(i);
    else if constexpr (T == kind::u64) return scramble(i);
    else if constexpr (T == kind::u64_counting) return std::uint64_t{i}; // The best case for a hash that does nothing.
    else {
        std::uint64_t v = scramble(i);
        std::string s = T == kind::long_text ? "customer/account/" : "";
        for (int c = 0; c < 12; ++c, v /= 26) s += static_cast<char>('a' + v % 26);
        return s;
    }
}
std::uint64_t digest(std::uint64_t k) { return k; }
std::uint64_t digest(const std::string& k) { return static_cast<unsigned char>(k.back()); }

volatile std::uint64_t sink;

double now() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

template<kind T, class C, bool Map>
struct bench {
    using key = decltype(make<T>(0));
    std::string_view impl, shape, type;
    std::size_t n, count, total;
    std::vector<key> in, out;      // Disjoint keys, count * n of each.
    std::vector<std::uint32_t> order;
    std::mt19937_64 rng{42};

    static constexpr bool iterates = requires(C& c) { c.begin(); };

    static void add(C& c, const key& k) {
        if constexpr (Map) c.emplace(k, 1u);
        else c.insert(k);
    }
    // Reads through a pointer or reference that the compiler knows nothing about.
    // It could otherwise use the key it searched for, which is equal, and drop
    // the search. Clang did that for sets.
    template<class V>
    static std::uint64_t look(const V& v) {
        const V* p = std::addressof(v);
        asm volatile("" : "+r"(p) : : "memory");
        return digest(*p);
    }
    // Finds a key that is there and reads what is stored with it.
    static std::uint64_t read(C& c, const key& k) {
        if constexpr (iterates) {
            if constexpr (Map) return look(c.find(k)->second);
            else return look(*c.find(k));
        } else return look(*c.get(k));
    }
    static std::uint64_t walk(C& c) {
        std::uint64_t sum = 0;
        if constexpr (iterates) {
            if constexpr (Map) for (auto&& [k, v] : c) sum += digest(k) + v;
            else for (auto&& k : c) sum += digest(k);
        } else {
            if constexpr (Map) c.for_each([&](const key& k, const auto& v) { sum += digest(k) + v; });
            else c.for_each([&](const key& k) { sum += digest(k); });
        }
        return sum;
    }

    void row(const char* op, double ns, double times) const {
        std::printf("%.*s,%.*s,%.*s,%zu,%s,%.4f\n", static_cast<int>(shape.size()), shape.data(), static_cast<int>(impl.size()), impl.data(),
                    static_cast<int>(type.size()), type.data(), n, op, ns / times);
    }
    template<class F>
    void time(const char* op, double times, F f) {
        const double start = now();
        f();
        row(op, now() - start, times);
    }
    template<class F>
    void probe(const char* op, F f) {
        time(op, static_cast<double>(order.size()), [&] {
            std::uint64_t sum = 0;
            for (auto o : order) sum += f(o);
            sink = sum;
        });
    }

    void run() {
        in.reserve(total);
        out.reserve(total);
        for (std::size_t i = 0; i < total; ++i) {
            in.push_back(make<T>(static_cast<std::uint32_t>(i)));
            out.push_back(make<T>(static_cast<std::uint32_t>(total + i)));
        }
        const std::size_t probes = std::min<std::size_t>(std::max<std::size_t>(total, 1 << 18), 1 << 20);
        for (std::size_t i = 0; i < probes; ++i) order.push_back(static_cast<std::uint32_t>(rng() % total));
        const double dt = static_cast<double>(total);

        std::vector<C> v(count);
        time("insert", dt, [&] { for (std::size_t c = 0; c < count; ++c) for (std::size_t i = 0; i < n; ++i) add(v[c], in[c * n + i]); });
        probe("find_hit", [&](std::uint32_t o) { return read(v[o / n], in[o]); });
        probe("contains_hit", [&](std::uint32_t o) { return static_cast<std::uint64_t>(v[o / n].count(in[o])); });
        probe("contains_miss", [&](std::uint32_t o) { return static_cast<std::uint64_t>(v[o / n].count(out[o])); });
        time("find_dependent", static_cast<double>(probes), [&] { // Each lookup waits for the one before.
            std::uint64_t sum = 0;
            for (std::size_t i = 0; i < probes; ++i) {
                const auto o = order[i ^ (sum & 1)];
                sum += read(v[o / n], in[o]);
            }
            sink = sum;
        });
        if constexpr (Map) probe("increment", [&](std::uint32_t o) { return ++v[o / n][in[o]]; });
        const std::size_t passes = std::max<std::size_t>(1, (1 << 19) / total);
        const auto iterate = [&] {
            std::uint64_t sum = 0;
            for (std::size_t p = 0; p < passes; ++p) for (auto& c : v) sum += walk(c);
            sink = sum;
        };
        time("iterate", dt * static_cast<double>(passes), iterate);
        std::vector<C> w;
        w.reserve(count);
        time("copy", dt, [&] { for (auto& c : v) w.push_back(c); });
        time("destroy", dt, [&] { w.clear(); });

        // Replace every element once. Fresh keys come in as random old ones go.
        std::vector<std::uint32_t> all(total);
        std::iota(all.begin(), all.end(), 0);
        std::shuffle(all.begin(), all.end(), rng);
        time("replace", dt, [&] {
            for (const auto o : all) {
                v[o / n].erase(in[o]);
                add(v[o / n], out[o]);
            }
        });
        probe("find_churned", [&](std::uint32_t o) { return read(v[o / n], out[o]); });
        time("iterate_churned", dt * static_cast<double>(passes), iterate);
        std::shuffle(all.begin(), all.end(), rng);
        time("erase", dt, [&] { for (const auto o : all) v[o / n].erase(out[o]); });

        // Read through iterators from before half of the elements were erased.
        if constexpr (iterates) {
            std::vector<typename C::iterator> its;
            for (std::size_t c = 0; c < count; ++c) for (std::size_t i = 0; i < n; ++i) add(v[c], in[c * n + i]);
            for (std::size_t i = 0; i < total; ++i) its.push_back(v[i / n].find(in[i]));
            for (std::size_t i = 1; i < total; i += 2) v[i / n].erase(in[i]);
            probe("old_iterator", [&](std::uint32_t o) {
                if constexpr (Map) return look(its[o & ~1u]->second);
                else return look(*its[o & ~1u]);
            });
        }

        { // Bytes per element, without the heap blocks of the strings themselves.
            double keys = 0;
            if constexpr (std::is_same_v<key, std::string>) for (auto& k : in) if (k.size() > 15) keys += static_cast<double>(malloc_usable_size(k.data()) + 8);
            counting_bytes = true;
            std::vector<C> c(count);
            for (std::size_t s = 0; s < count; ++s) for (std::size_t i = 0; i < n; ++i) add(c[s], in[s * n + i]);
            counting_bytes = false;
            row("bytes", static_cast<double>(heap_bytes) - keys, dt);
        }
    }
};

template<kind T, bool Map>
int dispatch(std::string_view impl, std::string_view shape, std::string_view type, std::size_t n, std::size_t least) {
    using key = decltype(make<T>(0));
    using hash = std::hash<key>; // The same one for everybody.
    const std::size_t count = std::max<std::size_t>(1, least / n);
    const auto go = [&]<class S, class M>(std::type_identity<S>, std::type_identity<M>) {
        bench<T, std::conditional_t<Map, M, S>, Map>{impl, shape, type, n, count, count * n, {}, {}, {}}.run();
        return 0;
    };
    using value = std::uint64_t;
    if (impl == "std") return go(std::type_identity<std::unordered_set<key>>(), std::type_identity<std::unordered_map<key, value>>());
    if (impl == "eastl") return go(std::type_identity<eastl::hash_set<key, hash>>(), std::type_identity<eastl::hash_map<key, value, hash>>());
    if (impl == "vibes") return go(std::type_identity<vibes::unordered_set<key>>(), std::type_identity<vibes::unordered_map<key, value>>());
    if (impl == "fast") return go(std::type_identity<vibes::fast_unordered_set<key>>(), std::type_identity<vibes::fast_unordered_map<key, value>>());
    if (impl == "fastfast") return go(std::type_identity<vibes::fastfast_unordered_set<key>>(), std::type_identity<vibes::fastfast_unordered_map<key, value>>());
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 5) return std::fprintf(stderr, "usage: %s impl set|map type n [least total keys]\n", argv[0]), 2;
    const std::string_view impl = argv[1], shape = argv[2], type = argv[3];
    const std::size_t n = std::strtoull(argv[4], nullptr, 10);
    const std::size_t least = argc > 5 ? std::strtoull(argv[5], nullptr, 10) : 1 << 16;
    const auto with = [&]<kind T>(std::integral_constant<kind, T>) {
        return shape == "map" ? dispatch<T, true>(impl, shape, type, n, least) : dispatch<T, false>(impl, shape, type, n, least);
    };
    if (type == "u32") return with(std::integral_constant<kind, kind::u32>());
    if (type == "u64") return with(std::integral_constant<kind, kind::u64>());
    if (type == "u64_counting") return with(std::integral_constant<kind, kind::u64_counting>());
    if (type == "text") return with(std::integral_constant<kind, kind::text>());
    if (type == "long_text") return with(std::integral_constant<kind, kind::long_text>());
    return 2;
}
