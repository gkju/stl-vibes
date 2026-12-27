// Replays the containers of one site. KEY is the type of key to build for.
#include "candidates.hpp"

#include <vibes/distmap.hpp>
#include <vibes/distset.hpp>
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#ifdef WITH_EASTL
#include <EASTL/map.h>
#include <EASTL/set.h>
#endif

#include <algorithm>
#include <chrono>

namespace profile {
// The distributions of a trace that is read at run time. They act exactly like the ones
// with template arguments, which are only read when a container is rebuilt.
struct measured_uniform {};
struct measured_quantiles {};
struct measured_dense {};
template<class K> struct measured { static inline fit now; };
} // namespace profile

namespace vibes::detail {
template<> constexpr bool is_dense<profile::measured_dense> = true;
template<class Key, class Bits, class Code>
struct places_for<Key, Bits, Code, profile::measured_uniform> {
    using type = uniform_places<Key, Bits, Code>;
    static constexpr bool known = true;
    static inline std::size_t expected = 0;
    static void knots(Bits* to) noexcept {
        to[0] = static_cast<Bits>(profile::measured<Key>::now.lo);
        to[1] = static_cast<Bits>(profile::measured<Key>::now.hi);
    }
};
template<class Key, class Bits, class Code>
struct places_for<Key, Bits, Code, profile::measured_quantiles> {
    using type = quantile_places<Bits>;
    static constexpr bool known = true;
    static inline std::size_t expected = 0;
    static void knots(Bits* to) noexcept { for (int i = 0; i < 33; ++i) to[i] = static_cast<Bits>(profile::measured<Key>::now.knots[i]); }
};
template<class Key>
struct window_for<Key, profile::measured_dense> {
    struct type {
        static constexpr bool known = true;
        static inline Key lo{}, hi{};
    };
};
} // namespace vibes::detail

namespace profile {
namespace {

template<std::size_t N> struct payload { std::uint32_t words[N / 4] = {}; };

template<class S> constexpr bool is_map = requires { typename S::mapped_type; };

struct result {
    double ns;
    std::size_t outside;
    u64 digest;
};

template<class S, class K>
result run(const recording& r, const site& s, const std::vector<std::vector<K>>& keys) {
    using clock = std::chrono::steady_clock;
    u64 digest = 0;
    std::size_t outside = 0;
    const auto start = clock::now();
    for (std::size_t c = 0; c < s.containers.size(); ++c) {
        const auto& calls = r.containers[s.containers[c]].calls;
        const K* k = keys[c].data();
        S set;
        auto at = set.end();
        u64 hits = 0;
        for (const entry& e : calls) {
            switch (e.what) {
            case call::insert:
            case call::load: {
                const auto p = [&] {
                    if constexpr (is_map<S>) return set.insert(typename S::value_type(*k++, typename S::mapped_type()));
                    else return set.insert(*k++);
                }();
                hits += p.second;
                at = p.first;
                break;
            }
            case call::erase:
                hits += set.erase(*k++);
                at = set.end();
                break;
            case call::find:
                at = set.find(*k++);
                hits += at != set.end();
                break;
            case call::bound:
                at = set.lower_bound(*k++);
                hits += at != set.end();
                break;
            case call::begin: at = set.begin(); break;
            case call::last: at = set.end(); break;
            case call::clear:
                set.clear();
                at = set.end();
                break;
            // Steps read each key they pass. A trace with steps after an erasure by key
            // does not say where they started, so they are left out for every type.
            case call::forward:
                for (u64 i = 0; i < e.key && at != set.end(); ++i) {
                    if constexpr (is_map<S>) asm volatile("" : : "m"(at->second));
                    else { const K read = *at; asm volatile("" : : "m"(read)); }
                    ++at;
                }
                break;
            case call::back:
                for (u64 i = 0; i < e.key && !set.empty(); ++i) {
                    if (at == set.begin()) break;
                    --at;
                }
                break;
            }
        }
        digest = digest * 31 + hits * 7 + set.size();
        if constexpr (requires { set.outside(); }) outside += set.outside();
    }
    return {std::chrono::duration<double, std::nano>(clock::now() - start).count(), outside, digest};
}

template<class K, class T>
struct types_for {
    template<class D> using fitted = vibes::distmap<K, T, D>;
    using std_t = std::map<K, T>;
    using vibes_t = vibes::map<K, T>;
    using fast_t = vibes::fastmap<K, T>;
#ifdef WITH_EASTL
    using eastl_t = eastl::map<K, T>;
#endif
};
template<class K>
struct types_for<K, void> {
    template<class D> using fitted = vibes::distset<K, D>;
    using std_t = std::set<K>;
    using vibes_t = vibes::set<K>;
    using fast_t = vibes::fastset<K>;
#ifdef WITH_EASTL
    using eastl_t = eastl::set<K>;
#endif
};

template<class K, class T>
std::vector<timing> time_all(const recording& r, const site& s, const fit& f, int rounds) {
    using t = types_for<K, T>;
    namespace dist = vibes::dist;
    using code = vibes::detail::order_code<K>;
    using bits = typename code::bits;
    measured<K>::now = f;
    vibes::detail::places_for<K, bits, vibes::detail::order_bits<K, std::less<K>>, measured_uniform>::expected = f.expected;
    vibes::detail::places_for<K, bits, vibes::detail::order_bits<K, std::less<K>>, measured_quantiles>::expected = f.expected;
    vibes::detail::window_for<K, measured_dense>::type::lo = code::from(static_cast<bits>(f.lo));
    vibes::detail::window_for<K, measured_dense>::type::hi = code::from(static_cast<bits>(f.hi));

    std::vector<std::vector<K>> keys;
    std::size_t count = 0;
    for (const auto c : s.containers) {
        auto& to = keys.emplace_back();
        for (const entry& e : r.containers[c].calls) if (trace::has_key(e.what)) to.push_back(code::from(static_cast<bits>(e.key)));
        count += r.containers[c].calls.size();
    }
    std::vector<timing> all;
    for (const char* name : types) all.push_back({name});
    u64 digest = 0;
    bool any = false;
    const auto one = [&]<class S>(std::type_identity<S>, type_id id) {
        const result x = run<S>(r, s, keys);
        if (any && x.digest != digest) throw std::runtime_error(std::string("replay: ") + types[id] + " disagrees with the others");
        digest = x.digest;
        any = true;
        const double ns = x.ns / static_cast<double>(std::max<std::size_t>(count, 1));
        if (all[id].ns == 0 || ns < all[id].ns) all[id].ns = ns;
        all[id].outside = static_cast<double>(x.outside);
    };
    for (int i = 0; i < rounds; ++i) {
        one(std::type_identity<typename t::std_t>(), std_);
#ifdef WITH_EASTL
        one(std::type_identity<typename t::eastl_t>(), eastl_);
#endif
        one(std::type_identity<typename t::vibes_t>(), vibes_);
        one(std::type_identity<typename t::fast_t>(), fast_);
        one(std::type_identity<typename t::template fitted<dist::uniform<>>>(), uniform_);
        one(std::type_identity<typename t::template fitted<measured_uniform>>(), uniform_fit);
        one(std::type_identity<typename t::template fitted<dist::quantiles<>>>(), quantiles_);
        one(std::type_identity<typename t::template fitted<measured_quantiles>>(), quantiles_fit);
        if constexpr (std::is_integral_v<K>) {
            one(std::type_identity<typename t::template fitted<dist::dense<>>>(), dense_);
            one(std::type_identity<typename t::template fitted<measured_dense>>(), dense_fit);
        }
    }
    return all;
}

} // namespace

// Values are only as large as in the program, up to 32 bytes.
template<>
std::vector<timing> replay_as<KEY>(const recording& r, const site& s, const fit& f, int rounds) {
    if (s.mapped_bytes == 0) return time_all<KEY, void>(r, s, f, rounds);
    if (s.mapped_bytes <= 4) return time_all<KEY, payload<4>>(r, s, f, rounds);
    if (s.mapped_bytes <= 8) return time_all<KEY, payload<8>>(r, s, f, rounds);
    return time_all<KEY, payload<32>>(r, s, f, rounds);
}

} // namespace profile
