// What happens when memory runs out in the middle of a change, and when a new value is
// one that the same map holds.
#include <vibes/distmap.hpp>
#include <vibes/distset.hpp>

#include "shapes.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <new>
#include <string>

#if defined(_MSC_VER) && !defined(__clang__)
#define __PRETTY_FUNCTION__ __FUNCSIG__
#endif
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::printf("%s:%d: %s\n  in %s\n", __FILE__, __LINE__, #__VA_ARGS__, __PRETTY_FUNCTION__); std::exit(1); } } while (0)

namespace {
namespace dist = vibes::dist;

long left = -1; // Allocations until one fails, or -1 for never.
bool refused = false;
template<class T>
struct failing : std::allocator<T> {
    template<class U> struct rebind { using other = failing<U>; };
    failing() = default;
    template<class U> failing(const failing<U>&) {}
    T* allocate(std::size_t n) {
        if (left == 0 || n > (std::size_t{1} << 32) / sizeof(T)) { refused = true; throw std::bad_alloc(); }
        left -= left > 0;
        return std::allocator<T>::allocate(n);
    }
};
std::string text(std::uint64_t i) { return std::to_string(i) + " is long enough for the heap"; }

template<class M, class Model>
void same(const M& m, const Model& model) {
    CHECK(m.inspect().valid() && m.size() == model.size());
    auto at = model.begin();
    m.for_each([&](const auto& k, const std::string& v) { CHECK(k == at->first && v == at->second); ++at; });
    CHECK(at == model.end());
}

// Allocations fail in every insertion. If it throws, nothing has changed.
template<class K, class Dist>
void no_memory(shape from) {
    vibes::distmap<K, std::string, Dist, std::less<K>, failing<K>> m;
    std::map<K, std::string> model;
    source<K> keys(from, 11);
    for (std::uint64_t i = 0; i < 6000; ++i) {
        const K k = keys();
        const bool fresh = !model.contains(k);
        for (long after = static_cast<long>(i % 4); ; ++after) {
            const std::string v = text(i);
            bool added = false;
            refused = false;
            left = after;
            try { CHECK(m.try_emplace(k, v).second == fresh); added = true; } catch (const std::bad_alloc&) { CHECK(refused); }
            left = -1;
            if (added) model.try_emplace(k, v);
            if (refused) same(m, model);
            if (added) break;
        }
        if (i % 3 == 2) { const K gone = keys(); CHECK(m.erase(gone) == model.erase(gone)); }
    }
    same(m, model);
}
// Allocations fail at every step of an assignment. The map is empty then, and
// can be used like any other. Value is with or without memory of its own.
template<class K, class Dist, class Value>
void failed_copies(shape from) {
    using Map = vibes::distmap<K, Value, Dist, std::less<K>, failing<K>>;
    source<K> keys(from, 14);
    for (int n : {1, 3, 20, 400}) {
        Map m;
        for (int i = 0; i < n; ++i) m.try_emplace(keys(), Value());
        for (long after = 0; ; ++after) {
            Map copy;
            copy.try_emplace(keys(), Value());
            refused = false;
            left = after;
            try { copy = m; } catch (const std::bad_alloc&) { CHECK(refused); }
            left = -1;
            std::map<K, Value> model;
            copy.for_each([&](const K& k, const Value& v) { model.try_emplace(k, v); });
            CHECK(copy.inspect().valid() && copy.size() == model.size() && copy.size() == (refused ? 0 : m.size()));
            for (int i = 0; i < 40; ++i) {
                const K k = keys();
                CHECK(copy.try_emplace(k, Value()).second == model.try_emplace(k, Value()).second);
            }
            CHECK(copy.inspect().valid() && copy.size() == model.size());
            for (const auto& [k, v] : model) CHECK(copy.contains(k));
            if (!refused) break;
        }
    }
}
struct heavy { // A copy allocates, which can fail.
    std::vector<int, failing<int>> v = std::vector<int, failing<int>>(3);
};
// The new value is a copy of one that is there, which moves when the map grows.
template<class K, class Dist>
void own_values(shape from) {
    vibes::distmap<K, std::string, Dist> m;
    std::map<K, std::string> model;
    source<K> keys(from, 12);
    std::vector<K> all{keys()};
    m.try_emplace(all[0], text(0));
    model.try_emplace(all[0], text(0));
    for (std::uint64_t i = 1; i < 6000; ++i) {
        const K k = keys(), old = all[i * 7 % all.size()];
        if (i % 2) { m.try_emplace(k, m.at(old)); model.try_emplace(k, model.at(old)); }
        else { m.insert_or_assign(k, m.at(old)); model.insert_or_assign(k, model.at(old)); }
        if (i % 5 == 0) m[old] = model[old] = text(i);
        all.push_back(k);
    }
    same(m, model);
}
// Many small maps, and a large one that is emptied key by key and then filled again.
template<class K, class Dist>
void small_maps(shape from) {
    using Map = vibes::distmap<K, std::string, Dist>;
    source<K> keys(from, 13);
    std::vector<Map> all(50);
    std::vector<std::map<K, std::string>> models(50);
    for (std::uint64_t i = 0; i < 3000; ++i) {
        Map& m = all[i * 7 % 50];
        auto& model = models[i * 7 % 50];
        const K k = i % 3 && !model.empty() ? model.begin()->first : keys();
        if (i % 5 == 4) CHECK(m.erase(k) == model.erase(k));
        else CHECK((m[k] += 'x') == (model[k] += 'x'));
        if (i % 401 == 0) m.clear(), model.clear();
        same(m, model);
    }
    Map& m = all[0];
    auto& model = models[0];
    for (int round = 0; round < 3; ++round) {
        for (std::uint64_t i = 0; i < 2000; ++i) { const K k = keys(); m[k] = model[k] = text(i); }
        same(m, model);
        while (!model.empty()) {
            const K k = model.begin()->first;
            CHECK(m.erase(k) == 1);
            model.erase(k);
        }
        same(m, model);
        for (std::uint64_t i = 0; i < 60; ++i) {
            const K k = keys();
            m[k] = model[k] = text(i);
            same(m, model);
        }
    }
}
template<class K, class Dist>
void both() {
    for (int i = 0; i < shapes; ++i) {
        own_values<K, Dist>(static_cast<shape>(i));
        failed_copies<K, Dist, int>(static_cast<shape>(i));
        failed_copies<K, Dist, heavy>(static_cast<shape>(i));
        small_maps<K, Dist>(static_cast<shape>(i));
        no_memory<K, Dist>(static_cast<shape>(i));
    }
}
// A range too large for one bit a number still holds every key.
void huge_ranges() {
    using all = dist::dense<std::uint64_t{0}, ~std::uint64_t{0}>;
    using most = dist::dense<std::uint64_t{0}, (std::uint64_t{1} << 62) - 1>;
    vibes::distset<std::uint64_t, all, std::less<std::uint64_t>, failing<std::uint64_t>> s;
    vibes::distset<std::uint64_t, most, std::less<std::uint64_t>, failing<std::uint64_t>> t;
    vibes::distmap<std::uint64_t, std::string, most, std::less<std::uint64_t>, failing<std::uint64_t>> m;
    for (std::uint64_t i = 0; i < 1000; ++i) CHECK(s.insert(i * 1000).second && t.insert(i * 1000).second && m.try_emplace(i * 1000, text(i)).second);
    CHECK(s.size() == 1000 && t.size() == 1000 && s.inspect().valid() && t.inspect().valid() && m.inspect().valid());
    for (std::uint64_t i = 0; i < 1000; ++i) CHECK(s.contains(i * 1000) && t.contains(i * 1000) && m.at(i * 1000) == text(i) && !s.contains(i * 1000 + 1));
}
} // namespace

int main() {
    both<std::uint32_t, dist::uniform<>>();
    both<double, dist::uniform<>>();
    both<std::int64_t, dist::quantiles<>>();
    both<int, dist::dense<>>();
    both<std::uint64_t, dist::dense<0, 5000>>();
    huge_ranges();
    std::puts("ok");
}
