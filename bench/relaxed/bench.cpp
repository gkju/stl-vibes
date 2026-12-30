// The relaxed containers beside std and others. One build times one kind of container, given by TYPE.
//   bench               every row, as name,nanoseconds
//   bench ROW,ROW...    only these
//   bench ROW SECONDS   one row for that long, for perf stat
#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <vibes/fast_unordered.hpp>
#include <vibes/fastbuffer.hpp>
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/grow.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <vibes/small.hpp>
#include <vibes/unordered.hpp>
#ifdef WITH_BOOST
#include <boost/unordered/unordered_flat_map.hpp>
#include <boost/unordered/unordered_flat_set.hpp>
#endif
#ifdef WITH_DENSE
#include <ankerl/unordered_dense.h>
#endif

namespace {

using u32 = std::uint32_t;
using u64 = std::uint64_t;
using edge = std::pair<int, int>;
using triangle = std::array<int, 3>;
using point = std::array<float, 3>;

// The hash is the same for all tables that need one.
struct hash {
    using is_avalanching = void;
    static u64 mix(u64 x) noexcept {
        const auto p = static_cast<unsigned __int128>(x) * 0x9e3779b97f4a7c15u;
        return static_cast<u64>(p) ^ static_cast<u64>(p >> 64);
    }
    template<class K>
    u64 operator()(const K& k) const noexcept {
        if constexpr (std::is_same_v<K, edge>) return mix(u64{static_cast<u32>(k.first)} << 32 | static_cast<u32>(k.second));
        else if constexpr (std::is_same_v<K, point>) {
            u32 w[3];
            std::memcpy(w, &k, sizeof w);
            return mix((u64{w[0]} << 32 | w[1]) ^ mix(w[2] + u64{0x1234567}));
        } else if constexpr (std::is_same_v<K, std::string>) return mix(std::hash<K>()(k));
        else if constexpr (sizeof(K) == 4) return mix(std::bit_cast<u32>(k));
        else return mix(std::bit_cast<u64>(k));
    }
};
// Numbers, pointers and strings get std::hash where that is what a program would use.
template<class K> using usual_hash = std::conditional_t<std::is_scalar_v<K> || std::is_same_v<K, std::string>, std::hash<K>, hash>;

template<class K> struct buffered : vibes::fastbufferset<K> { // Doesn't say what a change did.
    void insert(K k) { this->only_insert(k); }
    void erase(K k) { this->only_erase(k); }
};

struct std_ordered { template<class K> using set = std::set<K>; template<class K, class V> using map = std::map<K, V>; };
struct std_unordered { template<class K> using set = std::unordered_set<K, usual_hash<K>>; template<class K, class V> using map = std::unordered_map<K, V, usual_hash<K>>; };
struct vibes_ordered { template<class K> using set = vibes::set<K>; template<class K, class V> using map = vibes::map<K, V>; };
struct vibes_unordered { template<class K> using set = vibes::unordered_set<K, usual_hash<K>>; template<class K, class V> using map = vibes::unordered_map<K, V, usual_hash<K>>; };
struct fast { template<class K> using set = vibes::fastset<K>; template<class K, class V> using map = vibes::fastmap<K, V>; };
struct fastfast { template<class K> using set = vibes::fastfastset<K>; template<class K, class V> using map = vibes::fastfastmap<K, V>; };
struct lazy { template<class K> using set = vibes::lazyset<K>; template<class K, class V> using map = vibes::lazymap<K, V>; };
struct fastwrite { template<class K> using set = vibes::fastwriteset<K>; template<class K, class V> using map = vibes::fastwritemap<K, V>; };
struct fastbuffer { template<class K> using set = buffered<K>; };
struct fast_unordered { template<class K> using set = vibes::fast_unordered_set<K, usual_hash<K>>; template<class K, class V> using map = vibes::fast_unordered_map<K, V, usual_hash<K>>; };
struct fastfast_unordered { template<class K> using set = vibes::fastfast_unordered_set<K, usual_hash<K>>; template<class K, class V> using map = vibes::fastfast_unordered_map<K, V, usual_hash<K>>; };
struct grow { template<class K> using set = vibes::growset<K>; template<class K, class V> using map = vibes::growmap<K, V>; };
struct small { template<class K, class V> using map = vibes::smallmap<K, V, 2, vibes::fast_unordered_map<K, V, usual_hash<K>>>; };
#ifdef WITH_BOOST
struct boost_flat { template<class K> using set = boost::unordered_flat_set<K, hash>; template<class K, class V> using map = boost::unordered_flat_map<K, V, hash>; };
#endif
#ifdef WITH_DENSE
struct dense { template<class K> using set = ankerl::unordered_dense::set<K, hash>; template<class K, class V> using map = ankerl::unordered_dense::map<K, V, hash>; };
#endif
using type = TYPE;
template<class S> constexpr bool has_iterators = requires(S s) { s.begin(); };
template<class S> constexpr bool has_order = has_iterators<S> && requires(S s, typename S::key_type k) { s.lower_bound(k); };

double now() { return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
u64 sink;
std::vector<std::string> only; // Empty for every row.
double seconds = 0;
// Whether a row that ends like this is wanted. Setting up large sets for nothing would take most of the time.
bool wanted(const std::string& end) {
    return only.empty() || std::ranges::any_of(only, [&](const std::string& row) { return row.ends_with(end); });
}

// f returns the time it took. Setting up isn't part of that.
template<class F>
void row(const std::string& name, std::size_t calls, F f) {
    if (!only.empty() && std::ranges::find(only, name) == only.end()) return;
    double best = 1e300;
    const double start = now(), enough = seconds ? seconds * 1e9 : 5e7;
    for (int i = 0; i < 3 || now() - start < enough; ++i) best = std::min(best, f());
    std::printf("%s,%.2f\n", name.c_str(), best / static_cast<double>(calls));
    std::fflush(stdout);
}
template<class F>
double timed(F f) {
    const double start = now();
    sink += static_cast<u64>(f());
    return now() - start;
}

// ------------------------------------------------------- operations, on random 64-bit keys

template<class S>
void operations() {
    std::mt19937_64 r(7);
    for (const std::size_t n : {8u, 100u, 3000u, 100000u, 1000000u}) {
        const std::string end = "_" + std::to_string(n);
        if (!wanted(end)) continue;
        const std::size_t sets = std::max<std::size_t>(1, 3000 / n), all = n * sets;
        std::vector<long> in(n), out(n);
        for (long& k : in) k = static_cast<long>(r());
        for (long& k : out) k = static_cast<long>(r());
        std::vector<long> asked = in;
        std::shuffle(asked.begin(), asked.end(), r);
        std::vector<S> s(sets);
        const auto fill = [&] {
            for (S& x : s) {
                x.clear();
                for (const long k : in) x.insert(k);
            }
        };
        row("fill" + end, all, [&] {
            std::vector<S> fresh(sets);
            return timed([&] {
                for (S& x : fresh) for (const long k : in) x.insert(k);
                return 0;
            });
        });
        fill();
        for (const bool hit : {true, false}) row((hit ? "hit" : "miss") + end, all, [&] {
            return timed([&] {
                std::size_t there = 0;
                for (const S& x : s) for (const long k : hit ? asked : out) there += x.contains(k);
                return there;
            });
        });
        row("dependent" + end, all, [&] { // Each lookup waits for the one before.
            return timed([&] {
                std::size_t there = 0;
                for (const S& x : s) for (const long k : asked) there += x.contains(k ^ static_cast<long>(there >> 60));
                return there;
            });
        });
        if constexpr (requires(S x) { x.erase(0l); }) {
            row("change" + end, 2 * all, [&] {
                fill();
                return timed([&] {
                    for (S& x : s) for (std::size_t i = 0; i < n; ++i) {
                        x.insert(out[i]);
                        x.erase(in[i]);
                    }
                    return 0;
                });
            });
            fill();
        }
        if constexpr (has_iterators<S>) {
            const auto walk = [&] {
                return timed([&] {
                    long sum = 0;
                    for (S& x : s) for (auto it = x.begin(); it != x.end(); ++it) sum += *it;
                    return sum;
                });
            };
            row("first_walk" + end, all, [&] { fill(); return walk(); });
            row("walk" + end, all, walk);
        }
        if constexpr (requires(S x) { x.for_each([](long) {}); }) row("for_each" + end, all, [&] {
            return timed([&] {
                long sum = 0;
                for (S& x : s) x.for_each([&](long k) { sum += k; });
                return sum;
            });
        });
        if constexpr (has_iterators<S> && requires(S x) { x.erase(x.begin()); }) {
            row("walk_erase" + end, all, [&] {
                fill();
                return timed([&] {
                    long sum = 0;
                    for (S& x : s) for (auto it = x.begin(); it != x.end();) {
                        if (*it & 4) it = x.erase(it);
                        else sum += *it++;
                    }
                    return sum;
                });
            });
            fill();
        }
        if constexpr (has_order<S>) {
            const auto range = [&](S& x, long from) {
                long sum = 0;
                auto it = x.lower_bound(from);
                for (int i = 0; i < 10 && it != x.end(); ++i, ++it) sum += *it;
                return sum;
            };
            row("range10" + end, all, [&] {
                return timed([&] {
                    long sum = 0;
                    for (S& x : s) for (const long k : out) sum += range(x, k);
                    return sum;
                });
            });
            row("change_range10" + end, all, [&] { // The worst for leaves that wait to be sorted.
                fill();
                return timed([&] {
                    long sum = 0;
                    for (S& x : s) for (std::size_t i = 0; i < n; ++i) {
                        x.insert(out[i]);
                        x.erase(in[i]);
                        sum += range(x, out[i]);
                    }
                    return sum;
                });
            });
            fill();
        }
    }
}

// ------------------------------------------------------- the same on maps, with and without iterators

// What find() gave: an iterator, or something like a pointer to the value.
template<class M, class F>
bool is_there(M& m, const F& found) {
    if constexpr (has_iterators<M>) return found != m.end();
    else return static_cast<bool>(found);
}
template<class F>
auto& value_of(const F& found) {
    if constexpr (requires { found->second; }) return found->second;
    else return *found;
}

template<class M, class K>
void map_operations(const std::string& name, const std::vector<K>& keys, std::size_t n) {
    std::mt19937_64 r(9);
    const std::string end = "_" + std::to_string(n);
    if (!wanted(end)) return;
    const std::size_t maps = std::max<std::size_t>(1, 3000 / n), all = n * maps;
    const std::vector<K> in(keys.begin(), keys.begin() + static_cast<long>(n)), out(keys.begin() + static_cast<long>(n), keys.begin() + static_cast<long>(2 * n));
    std::vector<K> asked = in, others = out; // Copies, so that strings don't lie in the order they are asked for.
    std::shuffle(asked.begin(), asked.end(), r);
    std::shuffle(others.begin(), others.end(), r);
    std::vector<M> s(maps);
    const auto fill = [&] {
        for (M& m : s) {
            m.clear();
            for (const K& k : in) m.try_emplace(k, 1);
        }
    };
    row(name + "fill" + end, all, [&] {
        std::vector<M> fresh(maps);
        return timed([&] {
            for (M& m : fresh) for (const K& k : in) m.try_emplace(k, 1);
            return 0;
        });
    });
    fill();
    for (const bool hit : {true, false}) row(name + (hit ? "find" : "find_missing") + end, all, [&] {
        return timed([&] {
            long sum = 0;
            for (M& m : s) for (const K& k : hit ? asked : others) if (const auto at = m.find(k); is_there(m, at)) sum += value_of(at);
            return sum;
        });
    });
    if constexpr (requires(M m, K k) { m.get(k); }) row(name + "get" + end, all, [&] { // find() without an iterator, in every fast_unordered map.
        return timed([&] {
            long sum = 0;
            for (M& m : s) for (const K& k : asked) if (const auto at = m.get(k)) sum += *at;
            return sum;
        });
    });
    row(name + "add_to" + end, all, [&] {
        return timed([&] {
            for (M& m : s) for (const K& k : asked) m[k] += 1;
            return 0;
        });
    });
    if constexpr (requires(M m, K k) { m.lower_bound(k); }) row(name + "lower_bound" + end, all, [&] {
        return timed([&] {
            long sum = 0;
            for (M& m : s) for (const K& k : others) {
                const auto at = m.lower_bound(k);
                if constexpr (has_iterators<M>) { if (at != m.end()) sum += at->second; }
                else if (at) sum += *at.value;
            }
            return sum;
        });
    });
    if constexpr (requires(M m, K k) { m.erase(k); }) row(name + "change" + end, 2 * all, [&] {
        fill();
        return timed([&] {
            for (M& m : s) for (std::size_t i = 0; i < n; ++i) {
                m.try_emplace(out[i], 1);
                m.erase(in[i]);
            }
            return 0;
        });
    });
    fill();
    row(name + "sum" + end, all, [&] {
        return timed([&] {
            long sum = 0;
            for (M& m : s) {
                if constexpr (requires { m.for_each([](const K&, int) {}); }) m.for_each([&](const K&, int v) { sum += v; });
                else for (auto&& e : m) sum += e.second;
            }
            return sum;
        });
    });
}

template<class T>
void on_maps() {
    std::mt19937_64 r(7);
    std::vector<long> numbers(2000000);
    for (long& k : numbers) k = static_cast<long>(r());
    for (const std::size_t n : {8u, 100u, 3000u, 100000u, 1000000u}) map_operations<typename T::template map<long, int>>("map_", numbers, n);
    std::vector<std::string> names(200000);
    for (std::string& k : names) k = "a/path/that/doesnt/fit/in/the/object/" + std::to_string(r());
    for (const std::size_t n : {8u, 3000u, 100000u}) map_operations<typename T::template map<std::string, int>>("string_map_", names, n);
}

// ------------------------------------------- what meshes, solvers and graph programs do

struct mesh {
    std::vector<triangle> triangles;
    std::vector<point> points;
};
mesh grid(int n, bool shuffled) {
    mesh m;
    std::mt19937 r(5);
    const auto id = [&](int i, int j) { return i * (n + 1) + j; };
    const auto near = [&](int x) { return static_cast<float>(x) + static_cast<float>(r() % 1000) * 1e-4f; };
    for (int i = 0; i <= n; ++i) for (int j = 0; j <= n; ++j) m.points.push_back({near(i), near(j), static_cast<float>(i * j % 97)});
    for (int i = 0; i < n; ++i) for (int j = 0; j < n; ++j) {
        m.triangles.push_back({id(i, j), id(i + 1, j), id(i + 1, j + 1)});
        m.triangles.push_back({id(i, j), id(i + 1, j + 1), id(i, j + 1)});
    }
    if (shuffled) std::shuffle(m.triangles.begin(), m.triangles.end(), r);
    return m;
}

template<class T>
void programs() {
    for (const int n : {8, 60, 700}) for (const bool shuffled : {false, true}) {
        if (n == 8 && shuffled) continue;
        const std::string end = std::string(shuffled ? "_shuffled_" : "_") + std::to_string(n);
        if (!wanted(end)) continue;
        const mesh m = grid(n, shuffled);
        const int times = n == 8 ? 200 : 1;
        const std::size_t corners = m.triangles.size() * 3 * static_cast<std::size_t>(times);
        const auto repeat = [&](auto once) {
            return [&, once] {
                return timed([&] {
                    u64 sum = 0;
                    for (int i = 0; i < times; ++i) sum += static_cast<u64>(once());
                    return sum;
                });
            };
        };
        row("number_edges" + end, corners, repeat([&] {
            typename T::template map<edge, int> number;
            u64 sum = 0;
            for (const triangle& t : m.triangles) for (std::size_t i = 0; i < 3; ++i) {
                const int a = t[i], b = t[(i + 1) % 3];
                sum += static_cast<u64>(number.try_emplace(edge(std::min(a, b), std::max(a, b)), static_cast<int>(number.size())).first->second);
            }
            return sum;
        }));
        row("merge_points" + end, corners, repeat([&] {
            typename T::template map<point, int> number;
            u64 sum = 0;
            for (const triangle& t : m.triangles) for (const int v : t)
                sum += static_cast<u64>(number.try_emplace(m.points[static_cast<std::size_t>(v)], static_cast<int>(number.size())).first->second);
            return sum;
        }));
        row("assemble_matrix" + end, 3 * corners, repeat([&] {
            typename T::template map<edge, double> entries;
            for (const triangle& t : m.triangles) for (const int a : t) for (const int b : t) entries[edge(a, b)] += a == b ? 2.0 : -1.0;
            double sum = 0;
            for (auto&& e : entries) sum += e.second;
            return sum;
        }));
        row("visit_vertices" + end, corners, repeat([&] {
            typename T::template set<int> seen;
            u64 fresh = 0;
            for (const triangle& t : m.triangles) for (const int v : t) fresh += seen.insert(v).second;
            return fresh;
        }));
    }
    const mesh m = grid(200, false);
    std::vector<std::vector<int>> around(m.points.size());
    for (std::size_t t = 0; t < m.triangles.size(); ++t) for (const int v : m.triangles[t]) around[static_cast<std::size_t>(v)].push_back(static_cast<int>(t));
    row("neighbours_of_vertices", m.points.size() * 18, [&] {
        return timed([&] {
            u64 sum = 0;
            for (const auto& triangles : around) {
                typename T::template set<int> near;
                for (const int t : triangles) for (const int v : m.triangles[static_cast<std::size_t>(t)]) near.insert(v);
                for (auto&& v : near) sum += static_cast<u64>(v);
            }
            return sum;
        });
    });
    std::mt19937 r(3);
    std::vector<std::vector<std::pair<int, double>>> rows(2000);
    for (auto& w : rows) for (int i = 0; i < 20; ++i) w.push_back({static_cast<int>(r() % 50000), 1.5});
    row("add_sparse_rows", rows.size() * 20, [&] {
        return timed([&] {
            double sum = 0;
            for (std::size_t c = 0; c < rows.size(); c += 8) {
                typename T::template map<int, double> total;
                for (std::size_t i = c; i < c + 8; ++i) for (const auto& [j, x] : rows[i]) total[j] += x;
                for (auto&& e : total) sum += e.second;
            }
            return sum;
        });
    });
}

// ----------------------------------------------------------- very many very small maps

struct pair_of_doubles { double a, b; };

template<class M>
void lives() {
    std::mt19937_64 r(1);
    for (const std::size_t n : {1u, 2u, 3u, 8u}) {
        std::vector<int> keys(n);
        for (int& k : keys) k = static_cast<int>(r());
        const std::size_t maps = 6000 / n;
        const std::string end = "_" + std::to_string(n);
        row("map_life" + end, n * maps, [&] {
            return timed([&] {
                std::size_t sum = 0;
                for (std::size_t i = 0; i < maps; ++i) {
                    M m;
                    for (const int k : keys) m.try_emplace(k, pair_of_doubles{1, 2});
                    sum += m.size();
                }
                return sum;
            });
        });
        std::vector<M> all(maps);
        for (M& m : all) for (const int k : keys) m.try_emplace(k, pair_of_doubles{1, 2});
        row("tiny_map_find" + end, n * maps, [&] {
            return timed([&] {
                double sum = 0;
                for (M& m : all) for (const int k : keys) if (const auto at = m.find(k); is_there(m, at)) sum += value_of(at).b;
                return sum;
            });
        });
    }
}

template<class T, class... Ts> constexpr bool any_of = (std::is_same_v<T, Ts> || ...);
template<class T, class K> concept sets = requires { typename std::type_identity_t<typename T::template set<K>>; };
template<class T, class K, class V> concept maps = requires { typename std::type_identity_t<typename T::template map<K, V>>; };
template<class T>
void run() {
    if constexpr (sets<T, long>) operations<typename T::template set<long>>();
    if constexpr (sets<T, long> && maps<T, long, int>) {
        if constexpr (has_iterators<typename T::template map<long, int>>) programs<T>(); // They use the iterator that try_emplace returns.
    }
    if constexpr (any_of<T, fast, fastfast, lazy, fastwrite, fast_unordered, fastfast_unordered>) on_maps<T>();
    if constexpr (maps<T, int, pair_of_doubles>) lives<typename T::template map<int, pair_of_doubles>>();
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1) for (const char* p = argv[1]; *p; p += *p == ',') {
        const char* const end = p + std::strcspn(p, ",");
        only.emplace_back(p, end);
        p = end;
    }
    if (argc > 2) seconds = std::atof(argv[2]);
    std::free(std::malloc(1 << 16)); // Or the first large block pays for tidying the heap.
    run<type>();
}
