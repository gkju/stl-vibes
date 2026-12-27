// One process times one container, key type and size, and prints CSV rows.
// bench/ordered/run.py runs the matrix and compares the containers.
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include <EASTL/map.h>
#include <EASTL/set.h>
#include <EASTL/vector_map.h>
#include <EASTL/vector_set.h>

#include <malloc.h>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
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
long heap_bytes = 0, freed_bytes = 0;
}
void* operator new(std::size_t n) {
    void* p = std::malloc(n);
    if (!p) throw std::bad_alloc();
    if (counting_bytes) [[unlikely]] heap_bytes += static_cast<long>(malloc_usable_size(p) + 8);
    return p;
}
// EASTL's default allocator calls these two overloads. The program provides them.
void* operator new[](std::size_t n, const char*, int, unsigned, const char*, int) { return ::operator new(n); }
void* operator new[](std::size_t n, std::size_t, std::size_t, const char*, int, unsigned, const char*, int) { return ::operator new(n); }
void operator delete(void* p) noexcept {
    if (counting_bytes && p) [[unlikely]] freed_bytes += static_cast<long>(malloc_usable_size(p) + 8);
    std::free(p);
}
void operator delete[](void* p) noexcept { ::operator delete(p); }
void operator delete[](void* p, std::size_t) noexcept { ::operator delete(p); }
void operator delete(void* p, std::size_t) noexcept { ::operator delete(p); }

namespace {

// Bump allocation with a free list, so std:: can be timed without malloc.
template<class T>
struct arena_allocator {
    using value_type = T;
    struct state {
        std::vector<void*> blocks;
        void* free = nullptr;
        char* bump = nullptr;
        std::size_t left = 0, grow = 4;
        ~state() { for (void* b : blocks) ::operator delete(b); }
    };
    std::shared_ptr<state> s = std::make_shared<state>();
    using is_always_equal = std::false_type;
    arena_allocator() = default;
    arena_allocator(const arena_allocator&) = default;
    template<class U> arena_allocator(const arena_allocator<U>&) {}
    arena_allocator select_on_container_copy_construction() const { return {}; }
    T* allocate(std::size_t) {
        if (s->free) {
            void* p = s->free;
            s->free = *static_cast<void**>(p);
            return static_cast<T*>(p);
        }
        if (!s->left) {
            s->left = std::min<std::size_t>(s->grow, 32 * 1024 / sizeof(T));
            s->grow = s->left * 2;
            s->bump = static_cast<char*>(::operator new(s->left * sizeof(T)));
            s->blocks.push_back(s->bump);
        }
        --s->left;
        return reinterpret_cast<T*>(std::exchange(s->bump, s->bump + sizeof(T)));
    }
    void deallocate(T* p, std::size_t) {
        *reinterpret_cast<void**>(p) = s->free;
        s->free = p;
    }
    friend bool operator==(const arena_allocator& a, const arena_allocator& b) { return a.s == b.s; }
};

struct record { // Too large to copy into the tree of a vibes::set.
    std::uint64_t id, payload[3];
    friend bool operator<(const record& a, const record& b) { return a.id < b.id; }
};
struct point { // Small, but ordered by a comparator the library knows nothing about.
    std::uint32_t x, y;
};
struct by_y_then_x {
    bool operator()(const point& a, const point& b) const { return a.y != b.y ? a.y < b.y : a.x < b.x; }
};
template<class K> struct less_for { using type = std::less<K>; };
template<> struct less_for<point> { using type = by_y_then_x; };

// The splitmix64 and MurmurHash3 finalisers. Both are bijections, so distinct i
// give distinct keys. A plain odd multiplier is not enough here: its evenly
// spaced sequence made std::set insertion look nine times cheaper than lookup.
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

template<class T>
auto make(std::uint32_t i) {
    if constexpr (std::is_same_v<T, std::uint32_t>) return scramble32(i);
    else if constexpr (std::is_same_v<T, std::uint64_t>) return scramble(i);
    else if constexpr (std::is_same_v<T, record>) return record{scramble(i), {i, i, i}};
    else if constexpr (std::is_same_v<T, point>) return point{i, scramble32(i) >> 8};
    else {
        std::uint64_t v = scramble(i);
        std::string s;
        for (int c = 0; c < 12; ++c, v /= 26) s += static_cast<char>('a' + v % 26);
        return s;
    }
}
std::uint64_t digest(std::uint32_t k) { return k; }
std::uint64_t digest(std::uint64_t k) { return k; }
std::uint64_t digest(const record& k) { return k.id; }
std::uint64_t digest(const point& k) { return k.x; }
std::uint64_t digest(const std::string& k) { return static_cast<unsigned char>(k.back()); }

volatile std::uint64_t sink;
double now() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

using payload = std::uint64_t; // What maps hold.

template<class S> constexpr bool is_map = requires { typename S::mapped_type; };
template<class S> constexpr bool has_iterators = requires(S s) { s.begin(); };
template<class S> constexpr bool is_array = false; // Its iterators do not survive changes.
template<class... A> constexpr bool is_array<eastl::vector_set<A...>> = true;
template<class... A> constexpr bool is_array<eastl::vector_map<A...>> = true;
template<class S> constexpr bool is_lazy = false; // ++ works after erasing the key itself.
template<class... A> constexpr bool is_lazy<vibes::fastset<A...>> = true;
template<class... A> constexpr bool is_lazy<vibes::fastmap<A...>> = true;
template<class S> constexpr bool keeps_iterators = has_iterators<S> && !is_array<S>;
template<class K, class... A> constexpr bool keeps_iterators<vibes::fastset<K, A...>> = vibes::fastset<K, A...>::iterator::remembers;
template<class K, class... A> constexpr bool keeps_iterators<vibes::fastmap<K, A...>> = vibes::fastmap<K, A...>::iterator::remembers;

// The same few operations on every interface.
template<class S, class K>
auto insert(S& s, const K& k) {
    if constexpr (is_map<S>) {
        if constexpr (has_iterators<S>) return s.insert(typename S::value_type(k, digest(k))).first;
        else return s.try_emplace(k, digest(k));
    } else if constexpr (has_iterators<S>) return s.insert(k).first;
    else return s.insert(k);
}
template<class S, class Ref>
std::uint64_t read(const Ref& r) {
    if constexpr (is_map<S>) return r.second;
    else return digest(r);
}
template<class S, class K>
std::uint64_t find(const S& s, const K& k) {
    if constexpr (has_iterators<S>) return read<S>(*s.find(k));
    else if constexpr (is_map<S>) return *s.find(k);
    else return digest(*s.find(k));
}
template<class S, class K>
bool contains(const S& s, const K& k) {
    if constexpr (requires { s.contains(k); }) return s.contains(k);
    else return s.count(k) != 0;
}
template<class S, class K>
std::uint64_t lower_bound(const S& s, const K& k) {
    if constexpr (has_iterators<S>) {
        const auto it = s.lower_bound(k);
        return it == s.end() ? 0 : read<S>(*it);
    } else if constexpr (is_map<S>) {
        const auto e = s.lower_bound(k);
        return e ? *e.value : 0;
    } else {
        const auto p = s.lower_bound(k);
        return p ? digest(*p) : 0;
    }
}
template<class S>
std::uint64_t sum_all(const S& s) {
    std::uint64_t sum = 0;
    if constexpr (has_iterators<S>) for (auto&& v : s) sum += read<S>(v);
    else if constexpr (is_map<S>) s.for_each([&](const auto&, payload v) { sum += v; });
    else s.for_each([&](const auto& k) { sum += digest(k); });
    return sum;
}
template<class S, class K>
std::uint64_t sum_range(const S& s, const K& lo, const K& hi) {
    std::uint64_t sum = 0;
    if constexpr (has_iterators<S>) for (auto it = s.lower_bound(lo), end = s.lower_bound(hi); it != end; ++it) sum += read<S>(*it);
    else if constexpr (is_map<S>) s.for_each(lo, hi, [&](const auto&, payload v) { sum += v; });
    else s.for_each(lo, hi, [&](const auto& k) { sum += digest(k); });
    return sum;
}
template<class S>
void pop_first(S& s) {
    if constexpr (has_iterators<S>) s.erase(s.begin());
    else if constexpr (is_map<S>) s.erase(*s.first().key);
    else s.erase(*s.first());
}

template<class key, class Set>
struct bench {
    std::string_view impl, type;
    std::size_t n, sets, total;
    std::vector<key> in, out; // Disjoint keys, sets * n of each.
    std::vector<std::uint32_t> order;
    std::mt19937_64 rng{42};

    void row(const char* op, double value) const {
        std::printf("%.*s,%.*s,%zu,%s,%.4f\n", static_cast<int>(impl.size()), impl.data(), static_cast<int>(type.size()), type.data(), n, op, value);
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
    template<class F>
    void probe(const char* op, F f) {
        time(op, static_cast<double>(order.size()), [&] {
            std::uint64_t sum = 0;
            for (auto o : order) sum += f(o);
            sink = sum;
        });
    }
    void fill(std::vector<Set>& v) const { for (std::size_t s = 0; s < sets; ++s) for (std::size_t i = 0; i < n; ++i) insert(v[s], in[s * n + i]); }

    // One set that changes at random, with short walks in between. Every call counts the
    // same: adding a key, removing one, or searching and walking about 10 keys.
    void mixes() {
        std::vector<Set> v(sets);
        fill(v);
        time("iterate_first", static_cast<double>(total), [&] { // Nothing has asked for the order before.
            std::uint64_t sum = 0;
            for (const auto& s : v) sum += sum_all(s);
            sink = sum;
        });
        if (n < 256) return;
        Set& s = v[0];
        typename less_for<key>::type less;
        std::vector<key> keys(in.begin(), in.begin() + static_cast<std::ptrdiff_t>(n)), sorted = keys;
        std::sort(sorted.begin(), sorted.end(), less);
        std::vector<key> away(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(n));
        struct call { key k, hi; int what; }; // 0 adds, 1 removes, 2 walks from k to hi.
        for (unsigned walks : {0u, 1u, 10u, 50u, 90u}) {
            const std::size_t count = 1 << 19;
            std::vector<call> calls;
            while (calls.size() < count) {
                if (const std::size_t from = rng() % (n - 10); rng() % 100 < walks) calls.push_back({sorted[from], sorted[from + 10], 2});
                else { // A random key makes way for a fresh one.
                    key &old = keys[rng() % n], &fresh = away[rng() % n];
                    calls.push_back({fresh, fresh, 0});
                    calls.push_back({old, old, 1});
                    std::swap(old, fresh);
                }
            }
            const std::string name = "change_with_" + std::to_string(walks) + "%_walks";
            time(name.c_str(), static_cast<double>(calls.size()), [&] {
                std::uint64_t sum = 0;
                for (const call& c : calls) {
                    if (c.what == 0) insert(s, c.k);
                    else if (c.what == 1) s.erase(c.k);
                    else sum += sum_range(s, c.k, c.hi);
                }
                sink = sum;
            });
        }
    }

    void run() {
        in.reserve(total);
        out.reserve(total);
        for (std::size_t i = 0; i < total; ++i) {
            in.push_back(make<key>(static_cast<std::uint32_t>(i)));
            out.push_back(make<key>(static_cast<std::uint32_t>(total + i)));
        }
        const std::size_t probes = std::min<std::size_t>(std::max<std::size_t>(total, 1 << 18), 1 << 20);
        for (std::size_t i = 0; i < probes; ++i) order.push_back(static_cast<std::uint32_t>(rng() % total));
        const double each = static_cast<double>(total);
        const auto of = [&](std::uint32_t o) { return o / n; };

        std::vector<Set> v(sets);
        time("insert_random", each, [&] { fill(v); });
        probe("contains_hit", [&](auto o) { return contains(v[of(o)], in[o]); });
        probe("contains_miss", [&](auto o) { return contains(v[of(o)], out[o]); });
        probe("find_hit", [&](auto o) { return find(v[of(o)], in[o]); });
        probe("lower_bound", [&](auto o) { return lower_bound(v[of(o)], out[o]); });
        time("find_dependent", static_cast<double>(probes), [&] { // Each lookup waits for the one before.
            std::uint64_t sum = 0;
            for (std::size_t i = 0; i < probes; ++i) {
                const auto o = order[i ^ (sum & 1)];
                sum += find(v[of(o)], in[o]);
            }
            sink = sum;
        });
        const std::size_t passes = std::max<std::size_t>(1, (1 << 19) / total);
        const auto iterate = [&](const char* op) {
            time(op, each * static_cast<double>(passes), [&] {
                std::uint64_t sum = 0;
                for (std::size_t p = 0; p < passes; ++p) for (const auto& s : v) sum += sum_all(s);
                sink = sum;
            });
        };
        iterate("iterate");

        typename less_for<key>::type less;
        if (n >= 256) { // The time for all 100 keys, search included.
            std::vector<key> sorted(in.begin(), in.begin() + static_cast<std::ptrdiff_t>(n));
            std::sort(sorted.begin(), sorted.end(), less);
            const std::size_t ranges = 1 << 15;
            time("range_of_100", static_cast<double>(ranges), [&] {
                std::uint64_t sum = 0;
                for (std::size_t i = 0; i < ranges; ++i) {
                    const auto from = order[i] % (n - 100);
                    sum += sum_range(v[0], sorted[from], sorted[from + 100]);
                }
                sink = sum;
            });
        }

        // Replace every element once. Fresh keys come in as random old ones go.
        std::vector<std::uint32_t> all(total);
        std::iota(all.begin(), all.end(), 0);
        std::shuffle(all.begin(), all.end(), rng);
        time("replace_by_key", each * 2, [&] {
            for (auto o : all) {
                v[of(o)].erase(in[o]);
                insert(v[of(o)], out[o]);
            }
        });
        iterate("iterate_churned");
        if constexpr (keeps_iterators<Set>) {
            std::vector<typename Set::iterator> its;
            for (std::size_t i = 0; i < total; ++i) its.push_back(v[i / n].find(out[i]));
            // Put the first set of keys back, so that saved positions go stale.
            for (std::size_t s = 0; s < sets; ++s) insert(v[s], in[s * n]);
            probe("next_unmoved", [&](auto o) { // After one change, somewhere else.
                auto it = its[o];
                return ++it != v[of(o)].end() ? read<Set>(*it) : 0;
            });
            for (std::size_t i = 0; i < total; ++i) insert(v[i / n], in[i]);
            probe("next_from_old", [&](auto o) {
                auto it = its[o];
                return ++it != v[of(o)].end() ? read<Set>(*it) : 0;
            });
            std::shuffle(all.begin(), all.end(), rng);
            time("erase_iterator", each, [&] { for (auto o : all) v[of(o)].erase(its[o]); });
        } else {
            for (std::size_t i = 0; i < total; ++i) insert(v[i / n], in[i]);
            for (std::size_t i = 0; i < total; ++i) v[i / n].erase(out[i]);
        }
        time("pop_first_push", each, [&] {
            for (std::size_t i = 0; i < total; ++i) {
                pop_first(v[i / n]);
                insert(v[i / n], out[i]);
            }
        });
        std::vector<Set> w;
        w.reserve(sets);
        time("copy", each, [&] { for (auto& s : v) w.push_back(s); });
        time("destroy", each, [&] { w.clear(); });

        for (std::size_t s = 0; s < sets; ++s) std::sort(in.begin() + static_cast<std::ptrdiff_t>(s * n), in.begin() + static_cast<std::ptrdiff_t>(s * n + n), less);
        std::vector<Set> a(sets);
        time("insert_ascending", each, [&] { fill(a); });
        if constexpr (has_iterators<Set>) time("erase_all_forward", each, [&] { for (auto& s : a) for (auto it = s.begin(); it != s.end();) it = s.erase(it); });

        std::shuffle(in.begin(), in.end(), rng);
        mixes();
        std::vector<Set> b;
        counting_bytes = true;
        b.resize(sets);
        fill(b);
        counting_bytes = false;
        double bytes = static_cast<double>(heap_bytes) + static_cast<double>(sets * sizeof(Set)); // Without what vectors freed as they grew.
        bytes -= static_cast<double>(freed_bytes);
        row("bytes", bytes / each);

        // Last, because the fastest version has no iterators and the others should not run on a different heap.
        if constexpr (has_iterators<Set> && (!is_lazy<Set> || keeps_iterators<Set>)) time("walk_and_erase", each, [&] { // Every third key goes on the way.
            std::uint64_t sum = 0;
            for (auto& s : b) {
                int turn = 0;
                for (auto it = s.begin(); it != s.end();) {
                    sum += read<Set>(*it);
                    if (++turn % 3) ++it;
                    else if constexpr (is_lazy<Set>) {
                        if constexpr (is_map<Set>) s.erase(it->first);
                        else s.erase(*it);
                    } else it = s.erase(it);
                }
            }
            sink = sum;
        });
    }
};

template<class K, class S>
void go(std::string_view impl, std::string_view type, std::size_t n, std::size_t least) {
    const std::size_t sets = std::max<std::size_t>(1, least / n);
    bench<K, S>{impl, type, n, sets, sets * n, {}, {}, {}}.run();
}

template<class K>
int sets(std::string_view impl, std::string_view type, std::size_t n, std::size_t least) {
    using less = typename less_for<K>::type;
    if (impl == "std") go<K, std::set<K, less>>(impl, type, n, least);
    else if (impl == "std_arena") go<K, std::set<K, less, arena_allocator<K>>>(impl, type, n, least);
    else if (impl == "eastl") go<K, eastl::set<K, less>>(impl, type, n, least);
    else if (impl == "eastl_vector") go<K, eastl::vector_set<K, less>>(impl, type, n, least);
    else if (impl == "vibes") go<K, vibes::set<K, less>>(impl, type, n, least);
    else if (impl == "fast") go<K, vibes::fastset<K, less>>(impl, type, n, least);
    else if (impl == "fastfast") go<K, vibes::fastfastset<K, less>>(impl, type, n, least);
    else if (impl == "fastwrite") go<K, vibes::fastwriteset<K, less>>(impl, type, n, least);
    else return 2;
    return 0;
}
template<class K>
int maps(std::string_view impl, std::string_view type, std::size_t n, std::size_t least) {
    using less = typename less_for<K>::type;
    if (impl == "std") go<K, std::map<K, payload, less>>(impl, type, n, least);
    else if (impl == "std_arena") go<K, std::map<K, payload, less, arena_allocator<std::pair<const K, payload>>>>(impl, type, n, least);
    else if (impl == "eastl") go<K, eastl::map<K, payload, less>>(impl, type, n, least);
    else if (impl == "eastl_vector") go<K, eastl::vector_map<K, payload, less>>(impl, type, n, least);
    else if (impl == "vibes") go<K, vibes::map<K, payload, less>>(impl, type, n, least);
    else if (impl == "fast") go<K, vibes::fastmap<K, payload, less>>(impl, type, n, least);
    else if (impl == "fastfast") go<K, vibes::fastfastmap<K, payload, less>>(impl, type, n, least);
    else if (impl == "fastwrite") go<K, vibes::fastwritemap<K, payload, less>>(impl, type, n, least);
    else return 2;
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 4) return std::fprintf(stderr, "usage: %s impl type n [least total keys]\n", argv[0]), 2;
    const std::string_view impl = argv[1], type = argv[2];
    const std::size_t n = std::strtoull(argv[3], nullptr, 10);
    const std::size_t least = argc > 4 ? std::strtoull(argv[4], nullptr, 10) : 1 << 16;
    if (type == "u32") return sets<std::uint32_t>(impl, type, n, least);
    if (type == "u64") return sets<std::uint64_t>(impl, type, n, least);
    if (type == "point") return sets<point>(impl, type, n, least);
    if (type == "record") return sets<record>(impl, type, n, least);
    if (type == "text") return sets<std::string>(impl, type, n, least);
    if (type == "map_u32") return maps<std::uint32_t>(impl, type, n, least);
    if (type == "map_text") return maps<std::string>(impl, type, n, least);
    return 2;
}
