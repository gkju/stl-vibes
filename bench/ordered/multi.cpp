// The same as bench.cpp for sets and maps that allow equal keys. The type says how
// many times each key occurs: u32/4 is a multiset with four of each, and u32/all
// has a single key. run.py runs it with --types.
#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include <EASTL/map.h>
#include <EASTL/set.h>

#include <malloc.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <new>
#include <numeric>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif

namespace {
bool counting_bytes = false;
long heap_bytes = 0;
long size_of(void* p) { return static_cast<long>(malloc_usable_size(p) + 8); }
}
void* operator new(std::size_t n) {
    void* p = std::malloc(n);
    if (!p) throw std::bad_alloc();
    if (counting_bytes) [[unlikely]] heap_bytes += size_of(p);
    return p;
}
// EASTL's default allocator calls these two overloads. The program provides them.
void* operator new[](std::size_t n, const char*, int, unsigned, const char*, int) { return ::operator new(n); }
void* operator new[](std::size_t n, std::size_t, std::size_t, const char*, int, unsigned, const char*, int) { return ::operator new(n); }
void operator delete(void* p) noexcept {
    if (counting_bytes && p) [[unlikely]] heap_bytes -= size_of(p);
    std::free(p);
}
void operator delete[](void* p) noexcept { ::operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { ::operator delete(p); }
void operator delete(void* p, std::size_t) noexcept { ::operator delete(p); }

namespace {

// Both are bijections, so distinct i give distinct keys.
std::uint64_t scramble(std::uint64_t i) {
    i = (i + 1) * 0x9e3779b97f4a7c15ull;
    i = (i ^ i >> 30) * 0xbf58476d1ce4e5b9ull;
    i = (i ^ i >> 27) * 0x94d049bb133111ebull;
    return i ^ i >> 31;
}
template<class K>
K make(std::uint32_t i) {
    if constexpr (std::is_same_v<K, std::uint32_t>) {
        i = (i ^ i >> 16) * 0x85ebca6bu;
        i = (i ^ i >> 13) * 0xc2b2ae35u;
        return i ^ i >> 16;
    } else if constexpr (std::is_same_v<K, double>) return static_cast<double>(scramble(i) >> 12);
    else {
        std::uint64_t v = scramble(i);
        std::string s;
        for (int c = 0; c < 12; ++c, v /= 26) s += static_cast<char>('a' + v % 26);
        return s;
    }
}
[[maybe_unused]] std::uint64_t digest(std::uint32_t k) { return k; }
[[maybe_unused]] std::uint64_t digest(double k) { return static_cast<std::uint64_t>(k); }
[[maybe_unused]] std::uint64_t digest(const std::string& k) { return static_cast<unsigned char>(k.back()); }

volatile std::uint64_t sink;
double now() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

template<class S> constexpr bool is_map = requires { typename S::mapped_type; };

template<class key, class Set>
struct bench {
    std::string_view impl, type;
    std::size_t n, copies, sets, total;
    std::vector<key> in, out;        // sets * n keys in the order of insertion, and keys that never occur.
    std::vector<std::uint32_t> some; // Random places in them.
    std::mt19937_64 rng{42};
    using iterator = typename Set::iterator;

    static auto value(const key& k, std::uint32_t serial) {
        if constexpr (is_map<Set>) return typename Set::value_type(k, static_cast<typename Set::mapped_type>(serial));
        else return k;
    }
    template<class Ref>
    static std::uint64_t read(const Ref& r) {
        if constexpr (is_map<Set>) return static_cast<std::uint64_t>(r.second);
        else return digest(r);
    }
    static const key& key_of(const typename Set::value_type& v) {
        if constexpr (is_map<Set>) return v.first;
        else return v;
    }

    void row(const char* op, double v) const {
        std::printf("%.*s,%.*s,%zu,%s,%.4f\n", static_cast<int>(impl.size()), impl.data(), static_cast<int>(type.size()), type.data(), n, op, v);
    }
    // Compiled apart from the other cases, so that they don't decide what gets inlined here.
    template<class F>
    [[gnu::noinline]] static void alone(F& f) { f(); }
    template<class F>
    void time(const char* op, double count, F f) {
        const double start = now();
        alone(f);
        row(op, (now() - start) / count);
    }
    // f(place) for the first m random places. It returns something to add up.
    template<class F>
    void probe(const char* op, std::size_t m, double per_call, F f) {
        time(op, static_cast<double>(m) * per_call, [&] {
            std::uint64_t sum = 0;
            for (std::size_t i = 0; i < m; ++i) sum += f(some[i]);
            sink = sum;
        });
    }

    void run() {
        for (std::size_t s = 0; s < sets; ++s) {
            for (std::size_t i = 0; i < n; ++i) {
                in.push_back(make<key>(static_cast<std::uint32_t>(s * n + i / copies)));
                out.push_back(make<key>(static_cast<std::uint32_t>(total + s * n + i)));
            }
            std::shuffle(in.end() - static_cast<std::ptrdiff_t>(n), in.end(), rng);
        }
        const std::size_t probes = std::min<std::size_t>(std::max<std::size_t>(total, 1 << 18), 1 << 20);
        for (std::size_t i = 0; i < probes; ++i) some.push_back(static_cast<std::uint32_t>(rng() % total));
        const double each = static_cast<double>(total);
        const auto of = [&](std::size_t place) { return place / n; };
        const auto add = [&](std::vector<Set>& v) { for (std::size_t i = 0; i < total; ++i) v[of(i)].insert(value(in[i], static_cast<std::uint32_t>(i))); };

        std::vector<Set> v(sets);
        // What a program pays for containers that stay empty.
        if (sets >= 1024) time("visit_empty", static_cast<double>(sets), [&] {
            std::uint64_t sum = 0;
            for (Set& s : v) {
                s.erase(s.begin(), s.upper_bound(in[0]));
                sum += s.lower_bound(in[0]) == s.end();
            }
            sink = sum;
        });
        time("insert_random", each, [&] { add(v); });
        probe("find_hit", probes, 1, [&](auto o) { return read(*v[of(o)].find(in[o])); });
        probe("find_miss", probes, 1, [&](auto o) { return v[of(o)].find(out[o]) == v[of(o)].end(); });
        time("find_dependent", static_cast<double>(probes), [&] { // Each lookup waits for the one before.
            std::uint64_t sum = 0;
            for (std::size_t i = 0; i < probes; ++i) {
                const auto o = some[i ^ (sum & 1)];
                sum += read(*v[of(o)].find(in[o]));
            }
            sink = sum;
        });
        const std::size_t few = std::clamp<std::size_t>((1 << 22) / copies, 3, probes); // For work that grows with the number of copies.
        probe("count", few, 1, [&](auto o) { return v[of(o)].count(in[o]); });
        probe("equal_range", probes, 1, [&](auto o) {
            const auto r = v[of(o)].equal_range(in[o]);
            return read(*r.first) + (r.second == v[of(o)].end());
        });
        probe("walk_equal", few, static_cast<double>(copies), [&](auto o) { // For each element found.
            std::uint64_t sum = 0;
            for (auto r = v[of(o)].equal_range(in[o]); r.first != r.second; ++r.first) sum += read(*r.first);
            return sum;
        });
        const std::size_t passes = std::max<std::size_t>(1, (1 << 19) / total);
        const auto iterate = [&](const char* op) {
            time(op, each * static_cast<double>(passes), [&] {
                std::uint64_t sum = 0;
                for (std::size_t p = 0; p < passes; ++p) for (const Set& s : v) for (const auto& x : s) sum += read(x);
                sink = sum;
            });
        };
        iterate("iterate");

        // Take out one element by its iterator and put its key back, for each in random order.
        std::vector<iterator> its(total);
        std::vector<std::uint32_t> all(total);
        std::iota(all.begin(), all.end(), 0);
        for (Set& s : v) s.clear();
        for (std::size_t i = 0; i < total; ++i) its[i] = v[of(i)].insert(value(in[i], static_cast<std::uint32_t>(i)));
        std::shuffle(all.begin(), all.end(), rng);
        time("replace_by_iterator", each * 2, [&] {
            for (auto o : all) {
                Set& s = v[of(o)];
                s.erase(its[o]);
                its[o] = s.insert(value(in[o], o));
            }
        });
        iterate("iterate_churned");
        probe("next_from_old", probes, 1, [&](auto o) {
            auto it = its[o];
            return ++it == v[of(o)].end() ? 0 : read(*it);
        });
        time("pop_first_push", each, [&] {
            for (std::size_t i = 0; i < total; ++i) {
                Set& s = v[of(i)];
                s.erase(s.begin());
                s.insert(value(out[i], static_cast<std::uint32_t>(i)));
            }
        });
        for (Set& s : v) s.clear();
        // As solvers do it: search for the place first, then insert there.
        time("bound_then_hint", each, [&] {
            for (std::size_t i = 0; i < total; ++i) {
                Set& s = v[of(i)];
                s.insert(s.lower_bound(in[i]), value(in[i], static_cast<std::uint32_t>(i)));
            }
        });
        std::vector<Set> w;
        w.reserve(sets);
        time("copy", each, [&] { for (const Set& s : v) w.push_back(s); });
        std::vector<key> gone = in;
        for (std::size_t s = 0; s < sets; ++s) { // Each key once, in random order.
            const auto first = gone.begin() + static_cast<std::ptrdiff_t>(s * n), last = first + static_cast<std::ptrdiff_t>(n);
            std::sort(first, last);
            std::fill(std::unique(first, last), last, *first);
            std::shuffle(first, first + static_cast<std::ptrdiff_t>((n + copies - 1) / copies), rng);
        }
        time("erase_key", each, [&] {
            for (std::size_t s = 0; s < sets; ++s) for (std::size_t i = 0; i < (n + copies - 1) / copies; ++i) w[s].erase(gone[s * n + i]);
        });
        time("walk_and_erase", each, [&] { // Every third element goes on the way.
            std::uint64_t sum = 0;
            for (Set& s : v) {
                int turn = 0;
                for (auto it = s.begin(); it != s.end();) {
                    sum += read(*it);
                    if (++turn % 3) ++it;
                    else it = s.erase(it);
                }
            }
            sink = sum;
        });
        time("destroy", each * 2 / 3, [&] { v.clear(); });

        counting_bytes = true;
        std::vector<Set> b(sets);
        add(b);
        counting_bytes = false;
        row("bytes", static_cast<double>(heap_bytes) / each);

        std::vector<typename Set::value_type> sorted;
        for (const Set& s : b) for (const auto& x : s) sorted.push_back(x);
        w.clear();
        time("insert_sorted", each, [&] {
            for (std::size_t s = 0; s < sets; ++s) w.emplace_back(sorted.data() + s * n, sorted.data() + s * n + n);
        });
    }
};

template<class K, class S>
void go(std::string_view impl, std::string_view type, std::size_t n, std::size_t copies, std::size_t least) {
    const std::size_t sets = std::max<std::size_t>(1, least / n);
    bench<K, S>{impl, type, n, copies, sets, sets * n, {}, {}, {}}.run();
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 4) return std::fprintf(stderr, "usage: %s impl type/copies n [least total keys]\n", argv[0]), 2;
    const std::string_view impl = argv[1], type = argv[2], base = type.substr(0, type.find('/'));
    const std::size_t n = std::strtoull(argv[3], nullptr, 10);
    const std::size_t least = argc > 4 ? std::strtoull(argv[4], nullptr, 10) : 1 << 16;
    std::size_t copies = 1;
    if (base != type) {
        const std::string_view c = type.substr(base.size() + 1);
        copies = c == "all" ? n : std::min<std::size_t>(n, std::strtoull(c.data(), nullptr, 10));
    }
    const auto pick = [&]<class K, class Std, class Eastl, class Vibes>() {
        if (impl == "std") go<K, Std>(impl, type, n, copies, least);
        else if (impl == "eastl") go<K, Eastl>(impl, type, n, copies, least);
        else if (impl == "vibes") go<K, Vibes>(impl, type, n, copies, least);
        else return 2;
        return 0;
    };
    using u32 = std::uint32_t;
    using text = std::string;
    if (base == "u32") return pick.operator()<u32, std::multiset<u32>, eastl::multiset<u32>, vibes::multiset<u32>>();
    if (base == "map_f64") return pick.operator()<double, std::multimap<double, int>, eastl::multimap<double, int>, vibes::multimap<double, int>>();
    if (base == "map_text") return pick.operator()<text, std::multimap<text, u32>, eastl::multimap<text, u32>, vibes::multimap<text, u32>>();
    return 2;
}
