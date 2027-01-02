// distset and distmap against std::set and std::map, mostly with keys that do not
// follow the distribution they are told.
#include <vibes/distmap.hpp>
#include <vibes/distset.hpp>

#include "shapes.hpp"

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>

#ifndef VIBES_TEST_PART
#define VIBES_TEST_PART 0
#endif

#if defined(_MSC_VER) && !defined(__clang__)
#define __PRETTY_FUNCTION__ __FUNCSIG__
#endif
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::printf("%s:%d: %s\n  in %s\n", __FILE__, __LINE__, #__VA_ARGS__, __PRETTY_FUNCTION__); std::exit(1); } } while (0)

namespace {

template<class S, class Model>
void same(const S& s, const Model& model) {
    CHECK(s.inspect().valid());
    CHECK(s.size() == model.size() && s.empty() == model.empty());
    auto m = model.begin();
    for (auto it = s.begin(); it != s.end(); ++it, ++m) CHECK(m != model.end() && *it == *m);
    CHECK(m == model.end());
    auto it = s.end();
    for (auto r = model.rbegin(); r != model.rend(); ++r) CHECK(*--it == *r);
    CHECK(it == s.begin());
    auto back = s.rbegin();
    for (auto r = model.rbegin(); r != model.rend(); ++r, ++back) CHECK(back != s.rend() && *back == *r);
    CHECK(back == s.rend());
}

// An iterator that outlives changes stands for the first key not before its own.
template<class It, class Model>
void follow(const It& it, const It& end, const typename Model::key_type& key, const Model& model) {
    const auto m = model.lower_bound(key);
    CHECK((it == end) == (m == model.end()));
    if (m == model.end()) return;
    CHECK(*it == *m);
    const auto after = model.upper_bound(key);
    auto next = it;
    ++next;
    CHECK((next == end) == (after == model.end()));
    if (after != model.end()) CHECK(*next == *after);
    if (m != model.begin()) {
        auto back = it;
        CHECK(*--back == *std::prev(m));
    }
}

template<class K, class Dist, class C = std::less<K>>
void sets(shape from, std::uint64_t seed, int steps = 6000, int often = 1) {
    using Set = vibes::distset<K, Dist, C>;
    Set s;
    std::set<K, C> model;
    const C comp;
    std::vector<std::pair<typename Set::iterator, K>> old; // Never refreshed.
    source<K> keys(from, seed);
    std::mt19937_64 rng(seed + 1);
    const auto agree = [&](const auto& it, const auto& m) {
        CHECK((it == s.end()) == (m == model.end()));
        if (m != model.end()) CHECK(*it == *m);
    };
    for (int step = 0; step < steps; ++step) {
        const bool growing = step / (steps / 6 + 1) % 2 == 0;
        const K k = !model.empty() && rng() % 3 == 0 ? *model.lower_bound(std::min(keys(), *model.rbegin(), comp)) : keys();
        const int op = static_cast<int>(rng() % 100);
        if (op < (growing ? 60 : 15)) {
            const auto m = model.insert(k);
            const auto r = s.insert(k);
            CHECK(r.second == m.second && *r.first == k);
            if (rng() % static_cast<unsigned>(64 * often) == 0) old.emplace_back(r.first, k);
        } else if (op < (growing ? 65 : 60)) {
            CHECK(s.erase(k) == model.erase(k));
        } else if (op < (growing ? 68 : 85)) {
            const auto m = model.lower_bound(k);
            if (m == model.end()) continue;
            const auto next = s.erase(s.lower_bound(k));
            agree(next, model.erase(m));
        } else if (op == 90 && !growing) {
            const K other = keys();
            const K &lo = comp(other, k) ? other : k, &hi = comp(other, k) ? k : other;
            auto to = model.lower_bound(lo);
            for (int i = static_cast<int>(rng() % 200); i > 0 && to != model.lower_bound(hi); --i) ++to;
            const auto end = to == model.end() ? s.end() : s.find(*to);
            const auto next = s.erase(s.lower_bound(lo), end);
            agree(next, model.erase(model.lower_bound(lo), to));
        } else {
            agree(s.find(k), model.find(k));
            agree(s.lower_bound(k), model.lower_bound(k));
            agree(s.upper_bound(k), model.upper_bound(k));
            CHECK(s.contains(k) == (model.count(k) != 0) && s.count(k) == model.count(k));
        }
        CHECK(s.size() == model.size());
        if (step % (41 * often) == 0) for (const auto& [it, key] : old) follow(it, s.end(), key, model);
        if (step % (97 * often) == 0 || step + 1 == steps) {
            same(s, model);
            auto m = model.begin();
            s.for_each([&](const K& x) { CHECK(x == *m++); });
            CHECK(m == model.end());
            const K other = keys();
            m = model.lower_bound(k);
            s.for_each(k, other, [&](const K& x) { CHECK(x == *m++); });
            CHECK(m == (comp(k, other) ? model.lower_bound(other) : model.lower_bound(k)));
            int left = 40;
            s.for_each([&](const K&) { return --left > 0; });
            CHECK(left == std::max(0, 40 - static_cast<int>(model.size())));
        }
    }
    s.reserve(3 * s.size());
    same(s, model);
    Set copy(s), taken(std::move(s));
    CHECK(copy == taken && s.empty() && s.begin() == s.end() && !s.contains(keys()));
    same(copy, model);
    s = copy;
    int turn = 0;
    const std::size_t half = (copy.size() + 1) / 2;
    CHECK(erase_if(copy, [&](const K&) { return turn++ % 2 == 0; }) == half && copy.size() == taken.size() - half);
    CHECK(copy.inspect().valid());
    swap(copy, taken);
    CHECK(copy == s && (s.empty() || !(taken == s)));
    for (int i = 0; i < 300; ++i) { // Emptied from the front, as a queue.
        if (model.empty()) break;
        CHECK(*s.begin() == *model.begin());
        s.erase(s.begin());
        model.erase(model.begin());
    }
    same(s, model);
    CHECK(s.erase(s.begin(), s.end()) == s.end() && s.empty() && s.inspect().valid());
    s.insert(keys());
    CHECK(s.size() == 1);
}

// Values that own memory show double destruction and leaks to the sanitizers.
template<class K, class Dist>
void maps(shape from, std::uint64_t seed, int steps = 6000) {
    using Map = vibes::distmap<K, std::unique_ptr<int>, Dist>;
    using Text = vibes::distmap<K, std::string, Dist>;
    Map s;
    Text text;
    std::map<K, int> model;
    source<K> keys(from, seed);
    std::mt19937_64 rng(seed + 1);
    for (int step = 0; step < steps; ++step) {
        const bool growing = step / (steps / 6 + 1) % 2 == 0;
        const K k = !model.empty() && rng() % 3 == 0 ? model.lower_bound(std::min(keys(), model.rbegin()->first))->first : keys();
        const int v = static_cast<int>(rng() % 1000), op = static_cast<int>(rng() % 10);
        if (op < (growing ? 5 : 1)) {
            const bool fresh = model.emplace(k, v).second;
            CHECK(s.try_emplace(k, std::make_unique<int>(v)).second == fresh);
            const std::string value = std::to_string(v) + " long enough for the heap";
            if (v % 3 == 0) CHECK(text.insert({k, value}).second == fresh);
            else if (v % 3 == 1) CHECK(text.insert(text.end(), {k, value})->first == k);
            else CHECK(text.emplace_hint(text.begin(), k, value)->first == k);
        } else if (op == 5) {
            model[k] = v;
            s[k] = std::make_unique<int>(v);
            text.insert_or_assign(k, std::to_string(v) + " long enough for the heap");
        } else if (op < (growing ? 7 : 9)) {
            const auto n = model.erase(k);
            CHECK(s.erase(k) == n && text.erase(k) == n);
        } else {
            const auto m = model.lower_bound(k);
            auto i = s.lower_bound(k);
            CHECK((m == model.end()) == (i == s.end()));
            if (m != model.end()) {
                CHECK(i->first == m->first && *i->second == m->second);
                CHECK(text.at(m->first) == std::to_string(m->second) + " long enough for the heap");
            }
            CHECK(s.contains(k) == (model.count(k) != 0));
        }
        if (step % 211 == 0 || step + 1 == steps) {
            CHECK(s.inspect().valid() && text.inspect().valid() && s.size() == model.size());
            auto m = model.begin();
            for (auto [key, value] : s) CHECK(key == m->first && *value == (m++)->second);
            CHECK(m == model.end());
            m = model.begin();
            text.for_each([&](const K& key, const std::string& t) { CHECK(key == m->first && t == std::to_string((m++)->second) + " long enough for the heap"); });
        }
    }
    const Text copy(text);
    CHECK(copy == text && copy.inspect().valid());
    erase_if(text, [](const K&, const std::string& t) { return t[0] == '1'; });
    std::erase_if(model, [](const auto& e) { return std::to_string(e.second)[0] == '1'; });
    CHECK(text.size() == model.size() && text.inspect().valid());
    bool thrown = false;
    text.clear();
    try { text.at(keys()); } catch (const std::out_of_range&) { thrown = true; }
    CHECK(thrown);
}

#if VIBES_TEST_PART == 2
struct cuts { // Made for keys nobody inserts.
    static constexpr std::size_t expected = 500;
    static constexpr auto knots = [] {
        std::array<int, 33> a{};
        for (int i = 0; i < 33; ++i) a[static_cast<std::size_t>(i)] = i * i * 100;
        return a;
    }();
};
#endif

std::size_t allocated = 0;
template<class T>
struct counting : std::allocator<T> {
    template<class U> struct rebind { using other = counting<U>; };
    counting() = default;
    template<class U> counting(const counting<U>&) {}
    T* allocate(std::size_t n) { allocated += n * sizeof(T); return std::allocator<T>::allocate(n); }
};
// Most keys are close together and the others anywhere, and only the first are erased.
// The distribution must not be fitted again and again, which allocates every time.
template<class Dist>
void settles() {
    vibes::distset<int, Dist, std::less<int>, counting<int>> s;
    std::mt19937_64 rng(5);
    constexpr std::size_t calls = 200000;
    allocated = 0;
    for (std::size_t i = 0; i < calls; ++i) {
        s.insert(static_cast<int>(rng() % 10 ? rng() % 40000 : rng()));
        s.erase(static_cast<int>(rng() % 40000));
    }
    CHECK(allocated / calls < 1000);
}

// Around the size at which a second bucket comes, with memory that has to go back in the size it came.
std::map<void*, std::size_t> sizes_given;
template<class T>
struct matching : std::allocator<T> {
    template<class U> struct rebind { using other = matching<U>; };
    matching() = default;
    template<class U> matching(const matching<U>&) {}
    T* allocate(std::size_t n) {
        T* const p = std::allocator<T>::allocate(n);
        sizes_given[p] = n * sizeof(T);
        return p;
    }
    void deallocate(T* p, std::size_t n) {
        const auto it = sizes_given.find(p);
        CHECK(it != sizes_given.end() && it->second == n * sizeof(T));
        sizes_given.erase(it);
        std::allocator<T>::deallocate(p, n);
    }
};
struct plain_text { // Copied as bytes.
    int n = 0;
    char c = 0;
    plain_text() = default;
    plain_text(int count, char with) : n(count), c(with) {}
    friend bool operator==(const plain_text&, const plain_text&) = default;
};
template<class Mapped, class Dist>
void small_ones() {
    using Map = vibes::distmap<int, Mapped, Dist, std::less<int>, matching<std::pair<const int, Mapped>>>;
    const auto filled = [](int first, int n) {
        Map m;
        for (int i = 0; i < n; ++i) m.try_emplace((first + i * 7) % 101, 100, 'x');
        CHECK(m.inspect().valid() && m.size() == static_cast<std::size_t>(n));
        return m;
    };
    for (const int n : {0, 1, 2, 14, 15, 16, 17, 40, 90}) for (const int m : {0, 1, 2, 14, 15, 16, 17, 40, 90}) {
        const Map from = filled(3, n);
        Map to = filled(50, m);
        to = from;
        CHECK(to == from && to.inspect().valid());
        for (int i = 0; i < 101; ++i) {
            CHECK(to.contains(i) == from.contains(i));
            to.try_emplace(i, 5, 'y');
        }
        CHECK(to.size() == 101 && to.inspect().valid());
        for (int i = 100; i >= m; --i) CHECK(to.erase(i) == 1);
        CHECK(to.inspect().valid());
        Map third(std::move(to));
        CHECK(to.empty() && to.inspect().valid() && third.size() == static_cast<std::size_t>(m) && third.inspect().valid());
        to = std::move(third);
        third = from;
        swap(third, to);
        CHECK(to == from && to.inspect().valid() && third.inspect().valid());
        to.reserve(static_cast<std::size_t>(n + m));
        CHECK(to == from && to.inspect().valid());
    }
    CHECK(sizes_given.empty());
}

template<class K, class Dist>
void every_shape() {
    for (int i = 0; i < shapes; ++i) {
        sets<K, Dist>(static_cast<shape>(i), 7 + static_cast<std::uint64_t>(i));
        sets<K, Dist, std::greater<K>>(static_cast<shape>(i), 70 + static_cast<std::uint64_t>(i), 2000);
        maps<K, Dist>(static_cast<shape>(i), 100 + static_cast<std::uint64_t>(i), 3000);
    }
}

} // namespace

int main() {
    namespace dist = vibes::dist;
    settles<std::conditional_t<VIBES_TEST_PART == 3, dist::dense<>, std::conditional_t<VIBES_TEST_PART == 2, dist::quantiles<>, dist::uniform<>>>>();
#if VIBES_TEST_PART != 3
    using mostly = std::conditional_t<VIBES_TEST_PART == 1, dist::uniform<0, 100, 50>, std::conditional_t<VIBES_TEST_PART == 2, dist::quantiles<>, dist::uniform<>>>;
    small_ones<std::string, mostly>();
    small_ones<plain_text, mostly>();
#if defined(__x86_64__)
    static_assert(sizeof(vibes::distset<int, mostly>) <= 128 && sizeof(vibes::distmap<std::uint64_t, std::uint64_t, mostly>) <= 128);
#endif
#endif
#if VIBES_TEST_PART == 0
    every_shape<std::uint32_t, dist::uniform<>>();
    every_shape<int, dist::uniform<0, 100000, 1000>>();
    every_shape<std::int64_t, dist::uniform<-500, 100000>>();
    every_shape<std::pair<int, int>, dist::uniform<0, 1000>>();
#elif VIBES_TEST_PART == 1
    every_shape<double, dist::uniform<>>();
    every_shape<float, dist::uniform<0, 1>>();
    every_shape<std::pair<float, int>, dist::uniform<>>();
    every_shape<std::pair<float, float>, dist::uniform<0, 5000>>();
    every_shape<std::uint8_t, dist::uniform<>>();
    every_shape<std::uint64_t, dist::uniform<>>();
#elif VIBES_TEST_PART == 2
    every_shape<std::uint32_t, dist::quantiles<>>();
    every_shape<std::int64_t, dist::quantiles<cuts>>();
    every_shape<double, dist::quantiles<>>();
    every_shape<float, dist::quantiles<>>();
    every_shape<std::int16_t, dist::quantiles<cuts>>();
#else
    every_shape<int, dist::dense<>>();
    every_shape<std::uint64_t, dist::dense<0, 5000>>();
    every_shape<std::int64_t, dist::dense<>>();
    every_shape<std::int8_t, dist::dense<-128, 127>>();
#endif
#if VIBES_TEST_PART < 3 // Large enough for several levels of everything.
    using large = std::conditional_t<VIBES_TEST_PART == 1, std::uint64_t, std::uint32_t>;
    using fit = std::conditional_t<VIBES_TEST_PART == 2, dist::quantiles<>, dist::uniform<>>;
    for (int i = 0; i < shapes; ++i) sets<large, fit>(static_cast<shape>(i), 9, 150000, 150);
#else
    for (int i = 0; i < shapes; ++i) sets<std::uint32_t, dist::dense<>>(static_cast<shape>(i), 9, 150000, 150);
#endif
    std::puts("ok");
}
