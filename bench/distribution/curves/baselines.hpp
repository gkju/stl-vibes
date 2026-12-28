#pragma once
// Published structures with the calls that the benchmark needs. None of their code is in
// this repository: fetch.sh downloads it.
#include <alex/src/core/alex.h>
#include <lipp/src/core/lipp.h>
#include <pgm/include/pgm/pgm_index.hpp>
#include <pgm/include/pgm/pgm_index_dynamic.hpp>
#include <optional>
namespace baselines {
template<class K> struct alex_set {
    using key_type = K;
    mutable alex::Alex<K, char, alex::AlexCompare, std::allocator<std::pair<K, char>>, false> t;
    void insert(K k) { t.insert(k, 0); }
    std::size_t erase(K k) { return static_cast<std::size_t>(t.erase(k)); }
    bool contains(K k) const { return t.get_payload(k) != nullptr; }
    std::optional<K> lower_bound(K k) const { auto i = t.lower_bound(k); return i == t.end() ? std::nullopt : std::optional<K>(i.key()); }
    std::optional<K> first() const { auto i = t.begin(); return i == t.end() ? std::nullopt : std::optional<K>(i.key()); }
    template<class F> void for_each(F f) const { for (auto i = t.begin(); i != t.end(); ++i) f(i.key()); }
    std::size_t size() const { return t.size(); }
    bool empty() const { return t.empty(); }
};
template<class K> struct lipp_set { // Cannot erase.
    using key_type = K;
    LIPP<K, char> t;
    std::size_t n = 0;
    void insert(K k) { if (!n || !t.exists(k)) { t.insert(k, 0); ++n; } }
    bool contains(K k) const { return t.exists(k); }
    std::size_t size() const { return n; }
    bool empty() const { return !n; }
};
template<class K> struct pgm_dynamic {
    using key_type = K;
    pgm::DynamicPGMIndex<K, std::uint32_t> t;
    void insert(K k) { t.insert_or_assign(k, 1); }
    void erase(K k) { t.erase(k); }
    bool contains(K k) const { return t.find(k) != t.end(); }
    std::size_t size() const { return t.size(); }
};
template<class K, int Error> struct pgm_static { // A sorted array, which cannot change once searched.
    using key_type = K;
    mutable std::vector<K> v;
    mutable pgm::PGMIndex<K, Error> t;
    mutable bool ready = false;
    void insert(K k) { v.push_back(k); }
    [[gnu::noinline]] void build() const {
        std::sort(v.begin(), v.end());
        v.erase(std::unique(v.begin(), v.end()), v.end());
        t = pgm::PGMIndex<K, Error>(v);
        ready = true;
    }
    typename std::vector<K>::const_iterator at(K k) const {
        const auto r = t.search(k);
        return std::lower_bound(v.cbegin() + static_cast<std::ptrdiff_t>(r.lo), v.cbegin() + static_cast<std::ptrdiff_t>(r.hi), k);
    }
    bool contains(K k) const { const auto i = at(k); return i != v.cend() && *i == k; }
    std::size_t size() const { if (!ready) build(); return v.size(); }
};
} // namespace baselines
