// vibes::multiset and vibes::multimap against std::multiset and std::multimap.
#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include "keys.hpp"

#include <functional>
#include <map>
#include <memory>
#include <memory_resource>
#include <random>
#include <set>
#include <stdexcept>
#include <string_view>
#include <vector>

namespace {

// Replay random operations on both maps. The mapped value is a serial number, so
// the order of equal keys is compared too. Iterators to every living element are
// kept from insertion. Few distinct keys make runs that span many leaves.
template<class K, class C>
void differential(std::uint64_t seed, std::uint64_t distinct, C comp = {}, int steps = 60000) {
    using map = vibes::multimap<K, int, C>;
    using model_map = std::multimap<K, int, C>;
    map s(comp);
    model_map model(comp);
    struct saved { typename map::iterator it; typename model_map::iterator m; std::pair<const K, int>* address; };
    std::vector<saved> alive;
    std::vector<std::size_t> place; // Of each serial number in alive.
    std::mt19937_64 rng(seed);
    std::size_t largest = 0;
    const auto key = [&] { return make_key<K>(rng() % distinct * 0x9e3779b97f4a7c15ull >> 8); };
    const auto agree = [&](typename map::const_iterator it, typename model_map::const_iterator m) {
        CHECK((it == s.end()) == (m == model.end()));
        if (m != model.end()) CHECK(it->second == m->second);
    };
    const auto forget = [&](int serial) {
        const std::size_t i = place[static_cast<std::size_t>(serial)];
        alive[i] = alive.back();
        place[static_cast<std::size_t>(alive[i].m->second)] = i;
        alive.pop_back();
    };
    for (int step = 0; step < steps; ++step) {
        const bool growing = step / (steps / 4 + 1) % 2 == 0;
        const K k = key();
        const int op = static_cast<int>(rng() % 100);
        const bool many = rng() % 40 == 0; // Removing many at once is rare enough for long runs to form.
        if (op < (growing ? 65 : 20)) {
            const int serial = static_cast<int>(place.size());
            const std::pair<const K, int> v(k, serial);
            typename map::iterator it;
            typename model_map::iterator m;
            // The hint is a bound of the key, a random element or an end.
            saved hint{s.end(), model.end(), nullptr};
            switch (rng() % 5) {
            case 0: hint = {s.lower_bound(k), model.lower_bound(k), nullptr}; break;
            case 1: hint = {s.upper_bound(k), model.upper_bound(k), nullptr}; break;
            case 2: hint = {s.begin(), model.begin(), nullptr}; break;
            case 3: break;
            default: if (!alive.empty()) hint = alive[rng() % alive.size()];
            }
            switch (rng() % 8) {
            case 0: it = s.insert(v); m = model.insert(v); break;
            case 1: it = s.insert(std::pair<K, int>(v)); m = model.insert(v); break;
            case 2: it = s.emplace(k, serial); m = model.insert(v); break;
            case 3: it = s.emplace(std::piecewise_construct, std::forward_as_tuple(k), std::forward_as_tuple(serial)); m = model.insert(v); break;
            case 4: it = s.emplace_hint(hint.it, k, serial); m = model.emplace_hint(hint.m, k, serial); break;
            case 5: it = s.emplace_hint(hint.it, std::piecewise_construct, std::forward_as_tuple(k), std::forward_as_tuple(serial)); m = model.emplace_hint(hint.m, k, serial); break;
            default: it = s.insert(hint.it, v); m = model.insert(hint.m, v); break;
            }
            CHECK(it->second == serial);
            place.push_back(alive.size());
            alive.push_back({it, m, &*it});
            agree(std::next(it), std::next(m));
            if (m != model.begin()) agree(std::prev(it), std::prev(m));
            else CHECK(it == s.begin());
        } else if (op < (growing ? 80 : 75) && !alive.empty()) {
            const saved gone = alive[rng() % alive.size()];
            forget(gone.m->second);
            agree(s.erase(gone.it), model.erase(gone.m));
        } else if (op == 80 && (distinct > 1000 || (many && distinct > 10))) { // All equal keys at once.
            for (auto [a, b] = model.equal_range(k); a != b; ++a) forget(a->second);
            const auto count = model.erase(k);
            CHECK(s.erase(k) == count);
        } else if (op == 81 && many && !alive.empty()) {
            saved from = alive[rng() % alive.size()];
            auto to = from.m;
            auto sto = from.it;
            for (int i = static_cast<int>(rng() % 150); i > 0 && to != model.end(); --i, ++to, ++sto) forget(to->second);
            agree(s.erase(from.it, sto), model.erase(from.m, to));
        } else {
            const auto [a, b] = s.equal_range(k);
            const auto [c, d] = model.equal_range(k);
            agree(a, c);
            agree(b, d);
            agree(s.lower_bound(k), c);
            agree(s.upper_bound(k), d);
            agree(s.find(k), c == d ? model.end() : c); // Ours finds the first one, like libstdc++.
            CHECK(s.count(k) == model.count(k) && s.contains(k) == (c != d));
            const auto [e, f] = std::as_const(s).equal_range(k);
            CHECK(e == a && f == b);
        }
        CHECK(s.size() == model.size());
        largest = std::max(largest, s.size());
        if (step % 331 == 0 || step + 1 == steps) {
            check_tree(s);
            same(s, model);
            for (const saved& kept : alive) {
                CHECK(&*kept.it == kept.address && kept.address->second == kept.m->second);
                auto next = kept.it, prev = kept.it;
                agree(++next, std::next(kept.m));
                if (kept.m != model.begin()) agree(--prev, std::prev(kept.m));
            }
        }
    }
    CHECK(largest > 3000);
    const map copy(s);
    check_tree(copy);
    same(copy, model);
    CHECK(copy == s);
    if constexpr (requires(K x) { x < x; }) CHECK((copy <=> s) == 0);
    CHECK(erase_if(s, [](const auto& v) { return v.second % 3 == 0; }) == std::erase_if(model, [](const auto& v) { return v.second % 3 == 0; }));
    check_tree(s);
    same(s, model);
    for (const auto& v : copy) {
        const auto count = model.erase(v.first);
        CHECK(s.erase(v.first) == count);
    }
    CHECK(s.empty() && s.begin() == s.end());
}

template<class K, class C = std::less<K>>
void runs(std::uint64_t seed, C comp = {}) {
    for (std::uint64_t distinct : {1, 3, 50, 4000}) differential<K, C>(seed + distinct, distinct, comp);
}

// One key only, or one long run between others, built and emptied in every direction.
void long_runs() {
    constexpr int n = 40000;
    for (int others : {0, 1, 40, 1000}) for (int how = 0; how < 4; ++how) {
        vibes::multimap<int, int> s;
        for (int i = 1; i <= others; ++i) {
            s.emplace(-i, 0);
            s.emplace(i, 0);
        }
        auto hint = s.upper_bound(0);
        for (int i = 0; i < n; ++i) {
            if (how == 0) s.emplace(0, i);
            else if (how == 1) hint = s.emplace_hint(hint, 0, n - 1 - i); // Always before the last one.
            else if (how == 2) s.emplace_hint(s.end(), 0, i);
            else s.insert({0, i});
        }
        check_tree(s);
        CHECK(s.count(0) == n && s.count(1) == (others > 0) && s.count(-1) == (others > 0));
        auto [lo, hi] = s.equal_range(0);
        int expected = 0;
        for (auto it = lo; it != hi; ++it) CHECK(it->first == 0 && it->second == expected++);
        CHECK(expected == n);
        CHECK(s.find(0) == lo && s.lower_bound(0) == lo && s.upper_bound(0) == hi);
        CHECK((lo == s.begin()) == (others == 0) && (hi == s.end()) == (others == 0));
        if (how == 0) {
            CHECK(s.erase(0) == n);
        } else {
            for (int i = 0; i < n - 5; ++i) {
                if (how == 1) lo = s.erase(lo);
                else if (how == 2) s.erase(std::prev(hi));
                else s.erase(std::next(s.lower_bound(0), 2));
                if (i % 1024 == 0) check_tree(s);
            }
            CHECK(s.count(0) == 5 && s.erase(0) == 5);
        }
        check_tree(s);
        CHECK(s.size() == static_cast<std::size_t>(2 * others) && s.count(0) == 0 && !s.contains(0) && s.find(0) == s.end());
        CHECK(s.lower_bound(0) == s.upper_bound(0));
    }
}

// Every multiset of up to 6 elements over 3 keys, with every place for a hint.
void every_small_one() {
    struct item {
        int key, serial;
        bool operator<(const item& o) const { return key < o.key; }
    };
    for (int length = 0; length <= 6; ++length) {
        int codes = 1;
        for (int i = 0; i < length; ++i) codes *= 3;
        for (int code = 0; code < codes; ++code) for (int k = 0; k < 3; ++k) for (int at = -1; at <= length; ++at) {
            vibes::multiset<item> s;
            std::multiset<item> model;
            for (int i = 0, c = code; i < length; ++i, c /= 3) {
                CHECK(s.insert({c % 3, i})->serial == i);
                model.insert({c % 3, i});
            }
            if (at < 0) {
                s.insert({k, 99});
                model.insert({k, 99});
            } else {
                s.insert(std::next(s.begin(), at), {k, 99});
                model.insert(std::next(model.begin(), at), {k, 99});
            }
            const auto agree = [&] {
                CHECK(std::equal(s.begin(), s.end(), model.begin(), model.end(), [](const item& a, const item& b) { return a.serial == b.serial; }));
            };
            agree();
            CHECK(s.count({k, 0}) == model.count({k, 0}));
            CHECK(s.erase({k, 0}) == model.erase({k, 0}));
            agree();
        }
    }
}

// The arguments lie in elements of the container itself, which may go away.
void own_elements() {
    for (int copies : {1, 3, 40, 500}) {
        vibes::multimap<std::string, std::string> s;
        std::multimap<std::string, std::string> model;
        for (int i = 0; i < copies; ++i) for (int k = 0; k < 9; ++k) {
            const std::string key = "the same start and " + std::to_string(k), value = "a value on the heap " + std::to_string(i);
            s.emplace(key, value);
            model.emplace(key, value);
        }
        std::mt19937_64 gen(static_cast<std::uint64_t>(copies));
        while (!model.empty()) {
            const auto at = static_cast<std::ptrdiff_t>(gen() % model.size());
            const auto it = std::next(s.begin(), at);
            const auto m = std::next(model.begin(), at);
            CHECK(s.count(it->first) == model.count(m->first) && s.find(it->first) == s.lower_bound(it->first));
            CHECK(s.equal_range(it->first).second == s.upper_bound(it->first));
            const auto what = gen() % 100;
            if (what < 14) {
                s.insert(*it);
                model.insert(*m);
            } else if (what < 28) {
                s.insert(it, *it);
                model.insert(m, *m);
            } else if (what < 42) {
                s.emplace(it->first, it->second);
                model.emplace(m->first, m->second);
            } else if (what == 42) {
                CHECK(s.erase(it->first) == model.erase(m->first));
            } else {
                s.erase(it);
                model.erase(m);
            }
            CHECK(s.size() == model.size());
            if (model.size() % 64 == 0) {
                check_tree(s);
                CHECK(std::equal(s.begin(), s.end(), model.begin(), model.end()));
            }
        }
        CHECK(s.empty());
    }
}

// What std:: also does and maps with unique keys do not cover.
void interface() {
    using set = vibes::multiset<int>;
    static_assert(std::is_same_v<decltype(std::declval<set&>().insert(1)), set::iterator>);
    static_assert(std::is_same_v<decltype(std::declval<set&>().emplace(1)), set::iterator>);
    static_assert(std::is_same_v<decltype(std::declval<vibes::set<int>&>().insert(1)), std::pair<vibes::set<int>::iterator, bool>>);
    static_assert(std::is_same_v<vibes::multimap<int, long>::value_type, std::pair<const int, long>>);
    static_assert(std::is_same_v<decltype(*set().begin()), const int&> && std::bidirectional_iterator<set::iterator>);
    static_assert(std::is_nothrow_move_constructible_v<set> && std::is_nothrow_move_constructible_v<vibes::multimap<int, int>>);

    set a{3, 1, 3, 2, 3}, b;
    CHECK(a.size() == 5 && a.count(3) == 3);
    b = {7, 7};
    swap(a, b);
    CHECK(a.size() == 2 && b.count(3) == 3 && b < a && a != b);
    const std::vector<int> more{7, 1, 7};
    a.insert(more.begin(), more.end());
    CHECK(a.count(7) == 4 && *a.begin() == 1 && *a.rbegin() == 7);
    a.erase(*a.rbegin()); // The key lies in an element that goes away.
    CHECK(a.size() == 1);
    set moved(std::move(b));
    CHECK(b.empty() && moved.size() == 5);
    b.insert(4);
    CHECK(b.size() == 1);
    const vibes::multiset deduced{2, 2};
    static_assert(std::is_same_v<decltype(deduced), const set>);
    static_assert(std::is_same_v<decltype(vibes::set{2, 2}), vibes::set<int>>);
    static_assert(std::is_same_v<decltype(vibes::map{std::pair(1, 'a'), std::pair(2, 'b')}), vibes::map<int, char>>);
    static_assert(std::is_same_v<decltype(vibes::multimap{std::pair(1, 'a'), std::pair(1, 'b')}), vibes::multimap<int, char>>);
    CHECK(deduced.size() == 2);

    vibes::multimap<std::string, int, std::less<>> m{{"b", 1}, {"a", 2}, {"b", 3}};
    CHECK(m.count("b") == 2 && m.count(std::string_view("a")) == 1 && m.contains("a") && !m.contains("c"));
    const auto [lo, hi] = m.equal_range("b");
    CHECK(lo->second == 1 && std::next(lo)->second == 3 && hi == m.end());
    lo->second = 5;
    CHECK(m.find("b")->second == 5 && m.value_comp()(*m.begin(), *lo));
    const vibes::multimap copied(m.begin(), m.end());
    static_assert(std::is_same_v<decltype(copied), const vibes::multimap<std::string, int>>);
    CHECK(copied.count("b") == 2);

    vibes::multiset<std::unique_ptr<int>> u; // Only movable.
    u.insert(nullptr);
    u.insert(nullptr);
    u.emplace(std::make_unique<int>(1));
    CHECK(u.count(nullptr) == 2 && u.size() == 3);

    std::pmr::monotonic_buffer_resource pool;
    vibes::multiset<int, std::less<int>, std::pmr::polymorphic_allocator<int>> p(&pool), q(p);
    for (int i = 0; i < 1000; ++i) p.insert(i % 10);
    q = std::move(p); // The allocators differ, so the elements move one by one.
    CHECK(q.count(3) == 100 && p.empty());
    check_tree(q);

    vibes::multiset<double> zeros{0.0, -0.0, 0.0};
    CHECK(zeros.count(-0.0) == 3 && std::signbit(*std::next(zeros.begin())));
}

// Throws on the n-th comparison or copy.
int budget = -1, living = 0;
void spend() { if (budget >= 0 && budget-- == 0) throw std::runtime_error("injected"); }
struct fragile {
    int v, serial;
    fragile(int x, int s) : v(x), serial(s) { spend(); ++living; }
    fragile(const fragile& o) : v(o.v), serial(o.serial) { spend(); ++living; }
    ~fragile() { --living; }
    friend bool operator<(const fragile& a, const fragile& b) { spend(); return a.v < b.v; }
};
void exceptions() {
    {
        vibes::multiset<fragile> s;
        std::multimap<int, int> model;
        std::mt19937 rng(5);
        int failures = 0;
        for (int i = 0; i < 6000; ++i) {
            budget = -1;
            const fragile k(static_cast<int>(rng() % 60), i);
            const auto hint = s.upper_bound(k);
            budget = static_cast<int>(rng() % 24);
            try {
                if (i % 50 == 49) {
                    const auto count = s.erase(k);
                    budget = -1;
                    CHECK(count == model.erase(k.v));
                } else {
                    if (i % 3 == 0) s.insert(hint, k);
                    else if (i % 3 == 1) s.insert(k);
                    else s.emplace(k.v, i);
                    model.emplace(k.v, i);
                }
            } catch (const std::runtime_error&) { ++failures; }
            budget = -1;
            if (i % 50 == 0) check_tree(s);
            CHECK(s.size() == model.size() && living == static_cast<int>(model.size()) + 1);
        }
        CHECK(failures > 500);
        CHECK(std::equal(s.begin(), s.end(), model.begin(), model.end(), [](const fragile& a, const auto& b) { return a.v == b.first && a.serial == b.second; }));
    }
    CHECK(living == 0);
}

// Hints and iterators must not search, however long the run is.
long comparisons = 0;
struct tallied {
    bool operator()(int a, int b) const { ++comparisons; return a < b; }
};
void complexity() {
    vibes::multiset<int, tallied> s;
    for (int i = 0; i < 100000; ++i) s.insert(i % 4);
    comparisons = 0;
    CHECK(s.count(2) == 25000 && comparisons <= 60);
    comparisons = 0;
    auto it = std::next(s.lower_bound(2), 12345);
    const long search = comparisons;
    CHECK(search <= 30);
    for (int i = 0; i < 1000; ++i) it = s.insert(it, 2);
    CHECK(comparisons - search <= 2000);
    comparisons = 0;
    for (int i = 0; i < 2000; ++i) it = s.erase(it);
    CHECK(comparisons == 0);
    const std::vector<int> same(100000, 7);
    const vibes::multiset<int, tallied> built(same.begin(), same.end());
    CHECK(comparisons <= 100000 && built.size() == 100000);
}

// Runs of equal keys that end in the middle of a leaf, with it, or many leaves later.
template<class K, class C = std::less<K>>
void counts() {
    for (const int run : {1, 2, 3, 7, 31, 40, 100}) for (const int n : {49, 62, 100, 211, 1500}) {
        vibes::multiset<K, C> s;
        std::multiset<K, C> model;
        const auto agree = [&] {
            for (int i = -1; i <= n / run + 1; ++i) {
                const K k = make_key<K>(static_cast<std::uint64_t>(i + 2));
                CHECK(s.count(k) == model.count(k));
            }
        };
        for (int i = 0; i < n; ++i) {
            const K k = make_key<K>(static_cast<std::uint64_t>(i / run + 2));
            s.insert(k);
            model.insert(k);
        }
        agree();
        while (!model.empty()) { // Every third element goes, so leaves shrink and merge.
            auto it = s.begin();
            auto m = model.begin();
            for (int i = 0; m != model.end(); ++i) {
                if (i % 3 == 0) it = s.erase(it), m = model.erase(m);
                else ++it, ++m;
            }
            agree();
        }
    }
}

} // namespace

int main() {
    if constexpr (in_part(0)) {
        runs<int>(1);
        runs<int, std::greater<int>>(11);
        runs<std::uint64_t, std::less<>>(21);
        runs<signed char>(31);
        counts<int>();
        counts<std::uint64_t, std::greater<>>();
        counts<signed char>();
    }
    if constexpr (in_part(1)) {
        runs<std::string>(41);
        runs<std::string, std::greater<>>(51);
        runs<double>(61);
        counts<std::string>();
        counts<double>();
    }
    if constexpr (in_part(2)) {
        runs<pair_key, by_b_then_a>(71);
        runs<large_key>(81);
        runs<int, stateful>(91, stateful{1009});
        counts<large_key>();
    }
    if constexpr (in_part(3)) {
        long_runs();
        every_small_one();
        own_elements();
        interface();
        exceptions();
        complexity();
    }
}
