#pragma once
// What the replays share: the types, and a function that repeats the calls of a container.
#include "candidates.hpp"
#include "measured.hpp"

#include <vibes/fast_unordered.hpp>
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <vibes/unordered.hpp>
#ifdef WITH_EASTL
#include <EASTL/map.h>
#include <EASTL/set.h>
#endif

namespace profile {
namespace {

template<std::size_t N> struct payload { std::uint32_t words[N / 4] = {}; };

template<class S> constexpr bool is_map = requires { typename S::mapped_type; };

// Returns how many calls found or added something. k is the first of the keys.
template<class S, class K>
u64 play(S& set, const std::vector<entry>& calls, const K* k) {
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
            if constexpr (requires { set.lower_bound(*k); }) at = set.lower_bound(*k++);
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
                if constexpr (requires { --at; }) --at;
            }
            break;
        }
    }
    return hits;
}

template<class K, class T>
struct types_for {
    template<class D> using fitted = vibes::distmap<K, T, D>;
    using std_t = std::map<K, T>;
    using vibes_t = vibes::map<K, T>;
    using fast_t = vibes::fastmap<K, T>;
    using hash_t = vibes::unordered_map<K, T>;
    using fast_hash_t = vibes::fast_unordered_map<K, T>;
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
    using hash_t = vibes::unordered_set<K>;
    using fast_hash_t = vibes::fast_unordered_set<K>;
#ifdef WITH_EASTL
    using eastl_t = eastl::set<K>;
#endif
};

} // namespace
} // namespace profile
