// replay TRACE            lists the containers
// replay TRACE SITE TYPE  replays the calls of one of them, and prints ns a call and the number of hits
// TRACE is a file from a recording, or made:SHAPE:HOT:MISSING for made-up keys.
#include "../../../tools/profile/trace.hpp"
#include "fronts.hpp"
#include "../curves/baselines.hpp"
#include <unodb/art.hpp>
#include <roaring/roaring.hh>
#include <roaring/roaring64map.hh>
#include <vibes/distmap.hpp>
#include <vibes/distset.hpp>
#include <vibes/fast_unordered.hpp>
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <chrono>
#include <cstdio>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
using namespace profile;
template<std::size_t N> struct payload { std::uint32_t words[N / 4] = {}; };
using calls = std::vector<std::vector<entry>>;
struct result { double ns; u64 hits; };

template<class S, class K> result with_iterators(const std::vector<const std::vector<entry>*>& all, const std::vector<std::vector<K>>& keys, std::size_t count) {
    u64 hits = 0, sum = 0;
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t c = 0; c < all.size(); ++c) {
        const K* k = keys[c].data();
        S s;
        auto at = s.end();
        for (const entry& e : *all[c]) switch (e.what) {
            case call::insert: case call::load: {
                const auto p = [&] { if constexpr (fronts::is_map<S>) return s.insert(typename S::value_type(*k++, {})); else return s.insert(*k++); }();
                hits += p.second; at = p.first; break;
            }
            case call::erase: hits += s.erase(*k++); at = s.end(); break;
            case call::find: at = s.find(*k++); hits += at != s.end(); break;
            case call::bound: if constexpr (requires { s.lower_bound(*k); }) { at = s.lower_bound(*k++); hits += at != s.end(); } else { std::puts("cannot"); std::exit(3); } break;
            case call::begin: at = s.begin(); break;
            case call::last: at = s.end(); break;
            case call::clear: s.clear(); at = s.end(); break;
            case call::forward: for (u64 i = 0; i < e.key && at != s.end(); ++i) { if constexpr (fronts::is_map<S>) sum += static_cast<u64>(at->first); else sum += static_cast<u64>(*at); ++at; } break;
            default: break;
        }
    }
    asm volatile("" : : "r"(sum));
    return {std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / static_cast<double>(count), hits};
}
// For structures without iterators: add(k), drop(k) and has(k). Walks are left out, so
// only programs that hardly walk can be replayed.
template<class S, class K> result plain(const std::vector<const std::vector<entry>*>& all, const std::vector<std::vector<K>>& keys, std::size_t count) {
    u64 hits = 0, steps = 0;
    for (const auto* v : all) for (const entry& e : *v) {
        if (e.what == call::forward || e.what == call::back) steps += e.key;
        if (e.what == call::bound || (e.what == call::erase && !requires(S s, K k) { s.drop(k); })) { std::puts("cannot"); std::exit(3); }
    }
    if (steps * 4 > count) { std::puts("cannot"); std::exit(3); }
    const auto start = std::chrono::steady_clock::now();
    for (std::size_t c = 0; c < all.size(); ++c) {
        const K* k = keys[c].data();
        auto s = std::make_unique<S>();
        for (const entry& e : *all[c]) switch (e.what) {
            case call::insert: case call::load: hits += s->add(*k++); break;
            case call::erase: if constexpr (requires { s->drop(*k); }) hits += s->drop(*k++); break;
            case call::find: hits += s->has(*k++); break;
            case call::clear: s = std::make_unique<S>(); break;
            default: break;
        }
    }
    return {std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / static_cast<double>(count), hits};
}
template<class K, class P> struct alex_s {
    alex::Alex<K, P, alex::AlexCompare, std::allocator<std::pair<K, P>>, false> t;
    bool add(K k) { return t.insert(k, P()).second; }
    bool drop(K k) { return t.erase(k) != 0; }
    bool has(K k) { return t.get_payload(k) != nullptr; }
};
template<class K, class P> struct lipp_s {
    LIPP<K, P> t; bool any = false;
    bool add(K k) { if (any && t.exists(k)) return false; t.insert(k, P()); return any = true; }
    bool has(K k) { return any && t.exists(k); }
};
template<class K, class P> struct pgm_s {
    pgm::DynamicPGMIndex<K, P> t;
    bool has(K k) { return t.find(k) != t.end(); }
    bool add(K k) { if (has(k)) return false; t.insert_or_assign(k, P()); return true; }
    bool drop(K k) { if (!has(k)) return false; t.erase(k); return true; }
};
template<class K, class P> struct art_s {
    unodb::db<u64, unodb::value_view> t; P p{};
    bool add(K k) { return t.insert(k, unodb::value_view(reinterpret_cast<const std::byte*>(&p), sizeof p)); }
    bool drop(K k) { return t.remove(k); }
    bool has(K k) { return t.get(k).has_value(); }
};
template<class K> struct roaring_s {
    std::conditional_t<sizeof(K) == 4, roaring::Roaring, roaring::Roaring64Map> t;
    bool add(K k) { return t.addChecked(k); }
    bool drop(K k) { return t.removeChecked(k); }
    bool has(K k) { return t.contains(k); }
};
template<class K, class P, template<class...> class Map, template<class...> class Set> using either = std::conditional_t<std::is_void_v<P>, Set<K>, Map<K, std::conditional_t<std::is_void_v<P>, char, P>>>;
template<class K, class P> result pick(std::string_view t, const std::vector<const std::vector<entry>*>& all, const std::vector<std::vector<K>>& keys, std::size_t n) {
    constexpr bool set = std::is_void_v<P>;
    using V = std::conditional_t<set, char, P>;
    using W = std::conditional_t<set, std::uint32_t, P>;
    using tree = std::conditional_t<set, vibes::set<K>, vibes::map<K, V>>;
    const auto it = [&]<class S>(std::type_identity<S>) { return with_iterators<S, K>(all, keys, n); };
#define IT(name, S, M) if (t == name) return it(std::type_identity<std::conditional_t<set, S, M>>())
#define ONE(...) __VA_ARGS__
    IT("std", ONE(std::set<K>), ONE(std::map<K, V>));
    if (t == "vibes") return it(std::type_identity<tree>());
    IT("fast", vibes::fastset<K>, ONE(vibes::fastmap<K, V>));
    IT("std_hash", std::unordered_set<K>, ONE(std::unordered_map<K, V>));
    IT("fast_hash", vibes::fast_unordered_set<K>, ONE(vibes::fast_unordered_map<K, V>));
    IT("uniform", vibes::distset<K>, ONE(vibes::distmap<K, V>));
    IT("quantiles", ONE(vibes::distset<K, vibes::dist::quantiles<>>), ONE(vibes::distmap<K, V, vibes::dist::quantiles<>>));
    IT("dense", ONE(vibes::distset<K, vibes::dist::dense<>>), ONE(vibes::distmap<K, V, vibes::dist::dense<>>));
    IT("pieces", ONE(vibes::distset<K, vibes::dist::pieces<>>), ONE(vibes::distmap<K, V, vibes::dist::pieces<>>));
    if (t == "remembered") return it(std::type_identity<fronts::remembered<tree>>());
    if (t == "recent") return it(std::type_identity<fronts::recent<tree>>());
    if (t == "filtered") return it(std::type_identity<fronts::filtered<tree>>());
    if (t == "alex") return plain<alex_s<K, V>, K>(all, keys, n);
    if (t == "lipp") return plain<lipp_s<K, V>, K>(all, keys, n);
    if (t == "pgm") return plain<pgm_s<K, W>, K>(all, keys, n);
    if (t == "art") return plain<art_s<K, V>, K>(all, keys, n);
    if (t == "roaring") { if constexpr (set) return plain<roaring_s<K>, K>(all, keys, n); else { std::puts("cannot"); std::exit(3); } }
    std::puts("unknown type"); std::exit(2);
}
template<class K> result sized(std::string_view t, const recording& r, const site& s) {
    std::vector<const std::vector<entry>*> all;
    std::vector<std::vector<K>> keys;
    std::size_t n = 0;
    for (const auto c : s.containers) {
        all.push_back(&r.containers[c].calls);
        auto& to = keys.emplace_back();
        for (const entry& e : *all.back()) if (trace::has_key(e.what)) to.push_back(static_cast<K>(e.key));
        n += all.back()->size();
    }
    if (!s.mapped_bytes) return pick<K, void>(t, all, keys, n);
    if (s.mapped_bytes <= 4) return pick<K, payload<4>>(t, all, keys, n);
    if (s.mapped_bytes <= 8) return pick<K, payload<8>>(t, all, keys, n);
    return pick<K, payload<32>>(t, all, keys, n);
}
// "made:SHAPE:HOT:MISSING": 65,536 insertions of that shape, then a million lookups, of
// which HOT percent want the same 1% of the keys and MISSING percent want keys that are not there.
recording made(const std::string& what) {
    char shape[32]; int hot = 0, missing = 0;
    std::sscanf(what.c_str(), "made:%31[^:]:%d:%d", shape, &hot, &missing);
    const std::string_view f = shape;
    std::mt19937_64 rng(3);
    const auto unit = [&] { return std::uniform_real_distribution<double>()(rng); };
    std::normal_distribution<double> bell(0.5, 0.08);
    std::vector<double> centres(256); for (auto& c : centres) c = unit();
    const auto key = [&] {
        const double x = f == "bell" ? std::clamp(bell(rng), 0.0, 0.999) : f == "clustered" ? centres[rng() % 256] + 2e-7 * unit() : f == "dense" ? unit() * 3e-5 : unit();
        return static_cast<u64>(std::min(x, 0.999999) * 4294967296.0) & ~u64{1};
    };
    recording r; r.sites.resize(1); r.containers.resize(1);
    r.sites[0].name = "made"; r.sites[0].kind = "u32"; r.sites[0].key_bytes = 4; r.sites[0].containers = {0};
    std::vector<u64> in(65536); for (auto& k : in) k = key();
    auto& c = r.containers[0].calls;
    for (const u64 k : in) c.push_back({k, call::insert, false});
    for (int i = 0; i < 1000000; ++i) {
        u64 k = static_cast<int>(rng() % 100) < hot ? in[rng() % 655] : in[rng() % in.size()];
        if (static_cast<int>(rng() % 100) < missing) k |= 1;
        c.push_back({k, call::find, false});
    }
    return r;
}
int main(int argc, char** argv) {
    const recording r = std::string_view(argv[1]).starts_with("made:") ? made(argv[1]) : read(argv[1]);
    if (argc < 4) {
        for (std::size_t i = 0; i < r.sites.size(); ++i) {
            std::size_t n = 0; for (const auto c : r.sites[i].containers) n += r.containers[c].calls.size();
            std::printf("%zu %s %s %u %zu\n", i, r.sites[i].name.c_str(), r.sites[i].kind.c_str(), r.sites[i].mapped_bytes, n);
        }
        return 0;
    }
    const site& s = r.sites.at(static_cast<std::size_t>(std::atoi(argv[2])));
    result best{1e30, 0};
    for (int i = 0; i < 3; ++i) { const result x = s.key_bytes == 4 ? sized<u32>(argv[3], r, s) : sized<u64>(argv[3], r, s); if (x.ns < best.ns) best = x; }
    std::printf("%.3f %llu\n", best.ns, static_cast<unsigned long long>(best.hits));
}
