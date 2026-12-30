// Orders that read a table outside the container, as in Dijkstra's algorithm with a set
// of vertices by distance. The entry of a key changes while the key is not in the
// container, which is correct with std::set and std::map.
#include <vibes/fastbuffer.hpp>
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include "keys.hpp"
#include "unsorted.hpp"

#include <map>
#include <memory>
#include <random>
#include <set>
#include <vector>

namespace {

std::vector<int> table;

struct by_table {
    bool operator()(int a, int b) const { return table[a] != table[b] ? table[a] < table[b] : a < b; }
};
struct vertex { // Its own order reads the table, also through std::less.
    int id;
    friend bool operator<(const vertex& a, const vertex& b) { return by_table()(a.id, b.id); }
    friend bool operator>(const vertex& a, const vertex& b) { return b < a; }
};
struct wide_vertex { // Larger than what inner nodes copy.
    std::int64_t id, more[5];
    friend bool operator<(const wide_vertex& a, const wide_vertex& b) { return by_table()(static_cast<int>(a.id), static_cast<int>(b.id)); }
};
struct by_target { // Reads what the pointer points at, which is gone once the key is erased.
    bool operator()(const std::pair<int, int>* a, const std::pair<int, int>* b) const { return *a < *b; }
};

template<class K>
K key_for(int i) {
    if constexpr (std::is_same_v<K, wide_vertex>) return {i, {}};
    else return K{i};
}
template<class K>
int id_of(const K& k) {
    if constexpr (std::is_integral_v<K>) return k;
    else return static_cast<int>(k.id);
}
template<class T>
const auto& key_in(const T& x) { // Of an element, or of an entry of a map without iterators.
    if constexpr (requires { x.first; }) return x.first;
    else if constexpr (requires { *x.key; }) return *x.key;
    else return x;
}
// The key that it stands for, or -1 past the end. Some containers have no iterators.
template<class S, class It>
int id_at(const S& s, const It& it) {
    if constexpr (requires { it.key; }) return it ? id_of(*it.key) : -1;
    else if constexpr (requires { s.end(); }) return it == s.end() ? -1 : id_of(key_in(*it));
    else return it ? id_of(*it) : -1;
}

// Erase, change the entry, insert, for sizes on both sides of one leaf and of one inner node.
template<class Set, class Model>
void changes(int n, int steps, std::uint64_t seed) {
    using K = typename Set::key_type;
    constexpr bool is_map = requires { typename Model::mapped_type; };
    constexpr bool walks = requires(Set& c) { c.begin(); };
    std::mt19937_64 rng(seed);
    table.assign(static_cast<std::size_t>(n), 0);
    for (int& x : table) x = static_cast<int>(rng() % 1000);
    Set s;
    Model model;
    std::vector<char> in(static_cast<std::size_t>(n));
    const auto add = [&](int i) {
        if constexpr (is_map) {
            if constexpr (requires { s.try_emplace(key_for<K>(i), i); }) s.try_emplace(key_for<K>(i), i);
            else s.emplace(key_for<K>(i), i);
            model.emplace(key_for<K>(i), i);
        }
        else s.insert(key_for<K>(i)), model.insert(key_for<K>(i));
        in[i] = true;
    };
    const auto compare = [&] {
        CHECK(s.size() == model.size());
        std::vector<int> ids, wanted;
        if constexpr (walks) for (const auto& x : s) ids.push_back(id_of(key_in(x)));
        else s.for_each([&](const K& k, const auto&...) { ids.push_back(id_of(k)); });
        for (const auto& x : model) wanted.push_back(id_of(key_in(x)));
        CHECK(ids == wanted);
        if constexpr (requires { check_tree(s); }) check_tree(s);
    };
    for (int i = 0; i < n; ++i) add(i);
    for (int step = 0; step < steps; ++step) {
        const int i = static_cast<int>(rng() % static_cast<std::uint64_t>(n));
        const K k = key_for<K>(i);
        switch (rng() % 8) {
        case 0: // The smallest leaves, as in Dijkstra's algorithm.
            if (model.empty()) break;
            in[id_of(key_in(*model.begin()))] = false;
            if constexpr (walks) {
                CHECK(id_of(key_in(*s.begin())) == id_of(key_in(*model.begin())));
                s.erase(s.begin());
            } else CHECK(s.erase(key_in(*model.begin())));
            model.erase(model.begin());
            break;
        case 1: // Several in a row, up to or across the end of a leaf.
            if constexpr (walks) {
                if (!in[i]) break;
                auto from = s.find(k), to = from;
                auto model_from = model.find(k), model_to = model_from;
                for (int j = static_cast<int>(rng() % 40); j > 0 && model_to != model.end(); --j) {
                    in[id_of(key_in(*model_to))] = false;
                    ++model_to, ++to;
                }
                to = s.erase(from, to);
                model_to = model.erase(model_from, model_to);
                CHECK(id_at(s, to) == id_at(model, model_to));
            }
            break;
        case 2: // Lookups.
            CHECK(s.contains(k) == static_cast<bool>(in[i]));
            CHECK(id_at(s, s.lower_bound(k)) == id_at(model, model.lower_bound(k)));
            CHECK(id_at(s, s.upper_bound(k)) == id_at(model, model.upper_bound(k)));
            break;
        default:
            if (in[i]) CHECK(s.erase(k) && model.erase(k) == 1);
            // Keys that are not there may change at any time.
            for (int j = 0; j < 4; ++j) {
                const auto other = rng() % static_cast<std::uint64_t>(n);
                if (!in[other]) table[other] = static_cast<int>(rng() % 1000);
            }
            in[i] = false;
            table[i] = rng() % 4 ? static_cast<int>(rng() % 1000) : table[i] / 2;
            if (rng() % 8) add(i);
        }
        if (step % (n < 100 ? 7 : 199) == 0) compare();
    }
    compare();
    while (!model.empty()) { // Shrink it to nothing.
        const int i = id_of(key_in(*std::next(model.begin(), static_cast<long>(rng() % std::min<std::size_t>(model.size(), 50)))));
        CHECK(s.erase(key_for<K>(i)));
        model.erase(key_for<K>(i));
        table[i] = static_cast<int>(rng() % 1000);
        if (model.size() % 64 == 0) compare();
    }
}
template<class Set, class Model>
void sizes() {
    for (int seed = 0; seed < 6; ++seed) {
        changes<Set, Model>(20, 300, seed);
        changes<Set, Model>(60, 1500, seed);
        changes<Set, Model>(200, 3000, seed);
    }
    changes<Set, Model>(3000, 20000, 6);
}
template<class K, class C>
void sets() {
    using model = std::set<K, C>;
    sizes<vibes::fastset<K, C>, model>();
    sizes<vibes::fastfastset<K, C>, model>();
    sizes<unsorted_set<K, C>, model>();
    sizes<vibes::fastbufferset<K, C>, model>();
    sizes<vibes::set<K, C>, model>();
    sizes<vibes::multiset<K, C>, std::multiset<K, C>>();
}
template<class K, class C>
void maps() {
    using model = std::map<K, int, C>;
    sizes<vibes::fastmap<K, int, C>, model>();
    sizes<vibes::fastfastmap<K, int, C>, model>();
    sizes<vibes::fastwritemap<K, int, C>, model>();
    sizes<vibes::fastbuffermap<K, int, C>, model>();
    sizes<vibes::map<K, int, C>, model>();
    sizes<vibes::multimap<K, int, C>, std::multimap<K, int, C>>();
}

// Erased keys whose target is freed. The address sanitizer sees a comparison with them.
template<template<class...> class Set>
void targets() {
    using target = std::pair<int, int>;
    std::mt19937_64 rng(5);
    Set<const target*, by_target> s;
    std::set<const target*, by_target> model;
    std::vector<std::unique_ptr<target>> owned(400);
    const target middle(500, 0);
    for (int step = 0; step < 20000; ++step) {
        const auto i = rng() % owned.size();
        if (owned[i]) {
            CHECK(s.erase(owned[i].get()) && model.erase(owned[i].get()) == 1);
            owned[i].reset();
        } else {
            owned[i] = std::make_unique<target>(static_cast<int>(rng() % 1000), static_cast<int>(i));
            s.insert(owned[i].get());
            model.insert(owned[i].get());
        }
        const auto l = model.lower_bound(owned[step % owned.size()] ? owned[step % owned.size()].get() : &middle);
        const auto f = s.lower_bound(owned[step % owned.size()] ? owned[step % owned.size()].get() : &middle);
        if constexpr (requires { s.end(); }) CHECK((f == s.end()) == (l == model.end()) && (l == model.end() || *f == *l));
        else CHECK(!f == (l == model.end()) && (l == model.end() || *f == *l));
    }
    CHECK(s.size() == model.size());
}

// Numbers, and pairs of them, keep the layout that is faster to change.
using vibes::detail::bminus::inline_layout, vibes::detail::bminus::none;
static_assert(!inline_layout<int, none, std::less<int>>::tight && !inline_layout<std::pair<int, short>, none, std::less<>>::tight);
static_assert(inline_layout<vertex, none, std::less<vertex>>::tight && inline_layout<std::pair<int, vertex>, none, std::less<>>::tight);
static_assert(inline_layout<int, none, by_table>::tight);

} // namespace

int main() {
    if constexpr (in_part(0)) sets<int, by_table>();
    if constexpr (in_part(1)) maps<int, by_table>();
    if constexpr (in_part(2)) {
        sets<vertex, std::less<vertex>>();
        sizes<vibes::fastset<vertex, std::greater<>>, std::set<vertex, std::greater<>>>();
        sizes<vibes::fastset<wide_vertex>, std::set<wide_vertex>>();
    }
    if constexpr (in_part(3)) {
        maps<vertex, std::less<>>();
        targets<vibes::set>();
        targets<vibes::fastset>();
        targets<vibes::fastfastset>();
    }
}
