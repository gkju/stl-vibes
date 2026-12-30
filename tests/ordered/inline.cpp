// fastset, fastmap, fastfastset and fastfastmap against std::set and std::map.
#include <vibes/fastbuffer.hpp>
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>

#include "keys.hpp"

#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <stdexcept>
#include <tuple>
#include <vector>

namespace {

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

template<class K, class C, class Bare = vibes::fastfastset<K, C>>
void sets(std::uint64_t seed, C comp = {}, int steps = 40000) {
    using fast = vibes::fastset<K, C>;
    fast s(comp);
    Bare f(comp);
    std::set<K, C> model(comp);
    std::vector<std::pair<typename fast::iterator, K>> old; // Never refreshed.
    std::mt19937_64 rng(seed);
    const auto agree = [&](const auto& it, vibes::found<const K> p, const auto& m) {
        CHECK((it == s.end()) == (m == model.end()) && (p == nullptr) == (m == model.end()));
        if (p) CHECK(*it == *m && *p == *m);
    };
    for (int step = 0; step < steps; ++step) {
        const bool growing = step / (steps / 6 + 1) % 2 == 0;
        const K k = make_key<K>(rng());
        const int op = static_cast<int>(rng() % 100);
        if (op < (growing ? 60 : 15)) {
            const auto m = model.insert(k);
            const auto r = step % 2 ? s.insert(k) : std::pair(s.emplace_hint(s.end(), k), m.second);
            CHECK(r.second == m.second && *r.first == *m.first && f.insert(K(k)) == m.second);
            if (rng() % 64 == 0) old.emplace_back(r.first, *m.first);
        } else if (op < (growing ? 70 : 60)) {
            const auto n = model.erase(k);
            CHECK(s.erase(k) == n && f.erase(k) == (n != 0));
        } else if (op < (growing ? 75 : 85)) {
            const auto m = model.lower_bound(k);
            if (m == model.end()) continue;
            f.erase(*m);
            const auto next = s.erase(s.lower_bound(k));
            const auto n = model.erase(m);
            agree(next, f.lower_bound(k), n);
        } else if (op == 90 && !growing) {
            const K other = make_key<K>(rng());
            const K &lo = comp(other, k) ? other : k, &hi = comp(other, k) ? k : other;
            auto to = model.lower_bound(lo);
            for (int i = static_cast<int>(rng() % 200); i > 0 && to != model.lower_bound(hi); --i) ++to;
            const auto end = to == model.end() ? s.end() : s.find(*to);
            for (auto i = model.lower_bound(lo); i != to; ++i) f.erase(*i);
            const auto next = s.erase(s.lower_bound(lo), end);
            const auto n = model.erase(model.lower_bound(lo), to);
            CHECK((next == s.end()) == (n == model.end()) && (next == s.end() || *next == *n));
        } else {
            agree(s.find(k), f.find(k), model.find(k));
            agree(s.lower_bound(k), f.lower_bound(k), model.lower_bound(k));
            agree(s.upper_bound(k), f.upper_bound(k), model.upper_bound(k));
            CHECK(s.contains(k) == (model.count(k) != 0) && f.contains(k) == s.contains(k) && s.count(k) == model.count(k));
        }
        CHECK(s.size() == model.size() && f.size() == model.size());
        if constexpr (fast::iterator::remembers) if (step % 41 == 0) for (const auto& [it, key] : old) follow(it, s.end(), key, model);
        if (step % 97 == 0 || step + 1 == steps) {
            check_tree(s);
            check_tree(f);
            same(s, model);
            auto m = model.begin();
            f.for_each([&](const K& x) { CHECK(x == *m++); });
            CHECK(m == model.end());
            const K other = make_key<K>(rng());
            m = model.lower_bound(k);
            f.for_each(k, other, [&](const K& x) { CHECK(x == *m++); });
            CHECK(m == (comp(k, other) ? model.lower_bound(other) : model.lower_bound(k)));
            int left = 40;
            f.for_each([&](const K&) { return --left > 0; });
            CHECK(left == std::max(0, 40 - static_cast<int>(model.size())));
            if (!model.empty()) {
                CHECK(*f.first() == *model.begin() && *f.last() == *model.rbegin());
                auto it = s.end();
                auto back = s.crbegin();
                for (auto r = model.rbegin(); r != model.rend(); ++r, ++back) CHECK(*--it == *r && *back == *r);
                CHECK(it == s.begin() && back == std::as_const(s).rend());
            }
        }
    }
    fast copy(s), taken(std::move(s));
    CHECK(copy == taken && s.empty() && s.begin() == s.end());
    check_tree(copy);
    s = copy;
    int turn = 0;
    const std::size_t half = (copy.size() + 1) / 2;
    CHECK(erase_if(copy, [&](const K&) { return turn++ % 2 == 0; }) == half && copy.size() == taken.size() - half);
    check_tree(copy);
    CHECK(erase_if(f, [](const K&) { return true; }) == model.size() && f.empty() && !f.first() && !f.lower_bound(make_key<K>(1)));
    check_tree(f);
    swap(copy, taken);
    CHECK(copy == s && !(taken == s));
    const auto none_left = s.erase(s.begin(), s.end());
    CHECK(none_left == s.end() && s.empty());
    check_tree(s);
}

template<class K, class C, class Bare = vibes::fastfastmap<K, std::string, C>>
void maps(std::uint64_t seed, C comp = {}, int steps = 20000) {
    vibes::fastmap<K, std::string, C> s(comp);
    Bare f(comp);
    std::map<K, std::string, C> model(comp);
    std::mt19937_64 rng(seed);
    for (int step = 0; step < steps; ++step) {
        const bool growing = step / (steps / 6 + 1) % 2 == 0;
        const K k = make_key<K>(rng());
        const std::string v = std::to_string(rng() % 1000) + (rng() % 2 ? " and more than fits in place" : "");
        if (static_cast<int>(rng() % 100) < (growing ? 70 : 25)) {
            const bool fresh = !model.count(k);
            switch (rng() % 9) {
            case 0: s[k] = v; f[k] = v; model[k] = v; break;
            case 1: CHECK(s.insert({k, v}).second == fresh && f.try_emplace(k, v) == fresh); model.insert({k, v}); break;
            case 2: CHECK(s.try_emplace(k, 3, 'x').second == fresh && f.try_emplace(K(k), 3, 'x') == fresh); model.try_emplace(k, 3, 'x'); break;
            case 3: CHECK(s.emplace(k, v).second == fresh && f.try_emplace(k, v) == fresh); model.emplace(k, v); break;
            case 4: CHECK(s.emplace(std::pair(k, v.c_str())).second == fresh && f.try_emplace(k, v) == fresh); model.emplace(k, v); break;
            case 5: {
                const auto r = s.emplace(std::piecewise_construct, std::forward_as_tuple(k), std::forward_as_tuple(3, 'x'));
                CHECK(r.second == fresh && r.first->first == k && f.try_emplace(k, 3, 'x') == fresh);
                model.try_emplace(k, 3, 'x');
                break;
            }
            case 6: CHECK(s.emplace_hint(s.begin(), k, v)->first == k && f.try_emplace(k, v) == fresh); model.emplace(k, v); break;
            case 7: CHECK(s.insert(s.end(), {k, v})->first == k && f.try_emplace(k, v) == fresh); model.emplace(k, v); break;
            default: CHECK(s.insert_or_assign(k, v).second == fresh && f.insert_or_assign(k, v) == fresh); model.insert_or_assign(k, v);
            }
        } else {
            const auto n = model.erase(k);
            CHECK(s.erase(k) == n && f.erase(k) == (n != 0));
        }
        const auto m = model.lower_bound(k);
        const auto it = s.lower_bound(k);
        const auto e = f.lower_bound(k);
        CHECK((it == s.end()) == (m == model.end()) && !!e == (m != model.end()));
        if (e) {
            CHECK(it->first == m->first && it->second == m->second && *e.key == m->first && *e.value == m->second);
            it->second += "!";
            *e.value += "!";
            m->second += "!";
            CHECK(s.at(m->first) == m->second && *f.find(m->first) == m->second);
        }
        if (step % 97 == 0) {
            check_tree(s);
            check_tree(f);
            CHECK(s.size() == model.size());
            auto i = model.begin();
            for (auto [key, value] : std::as_const(s)) {
                CHECK(key == i->first && value == i->second);
                ++i;
            }
            CHECK(i == model.end());
            for (auto r = s.rbegin(); r != s.rend(); ++r) {
                --i;
                CHECK(r->first == i->first && (*r).second == i->second);
                r->second += "<";
                CHECK(s.at(i->first).back() == '<');
                r->second.pop_back();
            }
            CHECK(i == model.begin());
            f.for_each([&](const K& key, std::string& value) { CHECK(key == i->first && value == i->second); ++i; });
            CHECK(i == model.end());
        }
    }
    auto copy = f;
    CHECK(copy == f);
    copy.for_each([](const K&, std::string& value) { value += "?"; });
    CHECK(model.empty() || !(copy == f));
    CHECK(erase_if(s, [](const K&, const std::string& value) { return value.size() % 2; }) == static_cast<std::size_t>(std::count_if(model.begin(), model.end(), [](auto& p) { return p.second.size() % 2; })));
    check_tree(s);
    bool threw = false;
    try { decltype(f)().at(make_key<K>(1)); } catch (const std::out_of_range&) { threw = true; }
    CHECK(threw);
}

// Loops that change the set they walk over, which is what lazy iterators are for.
void loops() {
    vibes::fastset<int> s;
    for (int i = 0; i < 10000; ++i) s.insert(i);
    int seen = 0;
    for (auto it = s.begin(); it != s.end(); ++it, ++seen) if (*it % 3 == 0) s.erase(*it);
    CHECK(seen == 10000 && s.size() == 6666);
    seen = 0;
    for (auto it = s.begin(); it != s.end(); ++it, ++seen) if (*it < 10000) s.insert(*it + 20000);
    CHECK(seen == 2 * 6666 && s.size() == 2 * 6666);
    // Backwards, as with std::set: once *r is erased, r stands for the one before it.
    std::set<int> model;
    s.for_each([&](int k) { model.insert(k); });
    auto m = model.rbegin();
    for (auto r = s.rbegin(); r != s.rend();) {
        CHECK(*r == *m);
        const int k = *r;
        if (k % 4 == 0) CHECK(s.erase(k) == model.erase(k));
        else ++r, ++m;
    }
    CHECK(m == model.rend() && s.size() == model.size());
    while (!s.empty()) s.erase(s.begin());
    check_tree(s);
    const auto end = s.end();
    s.insert(1);
    CHECK(end == s.end() && s.begin() != end);
}

// How far an iterator looks for its key after a change, in comparisons.
long comparisons = 0;
// The number made from the first bytes of a text. The copies end where the text
// ends, so that the sanitizers see a load that reaches past it.
void first_bytes() {
    using namespace vibes::detail::bminus;
    std::mt19937_64 rng(5);
    for (std::size_t n = 0; n <= 24; ++n) for (int round = 0; round < 200; ++round) {
        const auto a = std::make_unique<char[]>(n), b = std::make_unique<char[]>(n);
        for (std::size_t i = 0; i < n; ++i) a[i] = b[i] = static_cast<char>(rng());
        std::uint64_t expected = 0;
        for (std::size_t i = 0; i < 8; ++i) expected = expected << 8 | (i < n ? static_cast<unsigned char>(a[i]) : 0);
        const std::string_view x(a.get(), n), y(b.get(), n);
        CHECK(prefix_of(x) == expected && same_text(x, y));
        for (std::size_t i = 8; i < n; ++i) {
            b[i] ^= 1;
            CHECK(!same_text(x, y));
            b[i] ^= 1;
        }
        if (n > 8) CHECK(!same_text(x, y.substr(0, n - 1)));
    }
}

struct tallied {
    bool operator()(int a, int b) const { ++comparisons; return a < b; }
};
void nearby() {
    vibes::fastset<int, tallied> s;
    for (int i = 0; i < 100000; ++i) s.insert(i * 7919 % 100000 * 4);
    const auto cost = [](auto f) {
        comparisons = 0;
        f();
        return comparisons;
    };
    auto it = s.find(200000);
    const auto far = s.begin();
    s.erase(399996);
    CHECK(cost([&] { CHECK(*it == 200000); }) <= 2); // Still in its place.
    s.insert(199999);
    CHECK(cost([&] { CHECK(*it == 200000); }) <= 9); // Moved inside its leaf.
    s.erase(200000);
    CHECK(cost([&] { CHECK(*it == 200004); }) <= 9); // Gone, and the next one is in the same leaf.
    for (int i = 1; i < 60; ++i) s.insert(200000 - i); // Splits the leaf, maybe more than once.
    CHECK(*it == 200004 && *far == 0);
    check_tree(s);

    // The old leaf can be free, in use for other keys, or not exist any more.
    std::vector<vibes::fastset<int, tallied>::iterator> old;
    for (int i = 0; i < 100000; i += 7) old.push_back(s.lower_bound(i * 4));
    std::vector<int> keys;
    for (const auto& o : old) keys.push_back(*o);
    const auto all = [&](const auto& model) { for (std::size_t i = 0; i < old.size(); ++i) follow(old[i], s.end(), keys[i], model); };
    std::set<int> model(s.begin(), s.end());
    for (int i = 0; i < 100000; ++i) if (i % 50) s.erase(i * 4), model.erase(i * 4);
    all(model);
    s.clear();
    all(std::set<int>());
    s.insert(12);
    all(std::set<int>{12});
    model = {12};
    for (int i = 0; i < 30000; ++i) s.insert(i * 13), model.insert(i * 13);
    all(model);
    vibes::fastset<int, tallied> other;
    for (int i = 0; i < 500; ++i) other.insert(i * 801);
    swap(s, other);
    all(std::set<int>(s.begin(), s.end()));
    s = std::move(other);
    all(model);
    const auto copy = s;
    s = copy;
    all(model);
}

int budget = -1, live = 0;
void spend() { if (budget >= 0 && budget-- == 0) throw std::runtime_error("injected"); }
struct fragile { // Moves cannot throw. Everything else can.
    std::string v;
    explicit fragile(int x) : v(std::to_string(x)) { spend(); ++live; }
    fragile(const fragile& o) : v(o.v) { spend(); ++live; }
    fragile(fragile&& o) noexcept : v(std::move(o.v)) { ++live; }
    fragile& operator=(const fragile&) = default;
    ~fragile() { --live; }
    friend bool operator==(const fragile&, const fragile&) = default;
    friend bool operator<(const fragile& a, const fragile& b) { spend(); return a.v < b.v; }
};
void exceptions() {
    {
        vibes::fastmap<fragile, fragile> s;
        std::set<std::string> model;
        std::mt19937 rng(5);
        int failures = 0;
        for (int i = 0; i < 6000; ++i) {
            budget = -1;
            const fragile k(static_cast<int>(rng() % 5000));
            budget = static_cast<int>(rng() % 24);
            try {
                s.try_emplace(k, 7);
                budget = -1;
                model.insert(k.v);
            } catch (const std::runtime_error&) {
                budget = -1;
                ++failures;
            }
            if (i % 50 == 0) check_tree(s);
            CHECK(s.size() == model.size() && live == 2 * static_cast<int>(model.size()) + 1);
        }
        CHECK(failures > 500);
        for (int limit = 0; limit < 400; limit += 13) {
            budget = limit;
            try { auto copy(s); CHECK(false); } catch (const std::runtime_error&) {}
            budget = -1;
            CHECK(live == 2 * static_cast<int>(model.size()));
        }
    }
    CHECK(live == 0);
}

// Assigning a list keeps the comparator, like in std.
struct directed {
    int sign;
    explicit directed(int s) : sign(s) {}
    bool operator()(int a, int b) const { return sign * a < sign * b; }
};
bool downwards(int a, int b) { return b < a; }

template<class S, class C>
void assign_list(const C& by, const auto& before, const auto& after) {
    S s(by);
    for (int round = 0; round < 2; ++round) {
        s.insert(before);
        s = after;
        CHECK(s.size() == after.size());
        std::vector<int> keys;
        s.for_each([&](const auto& k, const auto&...) { keys.push_back(k); });
        CHECK((keys == std::vector<int>{3, 2, 1}));
        s = {};
        CHECK(s.empty());
    }
}
template<class C>
void assign_lists(const C& by) {
    const std::initializer_list<int> a{5, 6, 1}, b{2, 1, 3};
    assign_list<vibes::fastset<int, C>>(by, a, b);
    assign_list<vibes::fastfastset<int, C>>(by, a, b);
    assign_list<vibes::fastwriteset<int, C>>(by, a, b);
    assign_list<vibes::fastbufferset<int, C>>(by, a, b);
    using pairs = std::initializer_list<std::pair<int, int>>;
    const pairs c{{5, 0}, {1, 0}}, d{{2, 1}, {1, 1}, {3, 1}};
    assign_list<vibes::fastmap<int, int, C>>(by, c, d);
    assign_list<vibes::fastfastmap<int, int, C>>(by, c, d);
    assign_list<vibes::fastwritemap<int, int, C>>(by, c, d);
    assign_list<vibes::fastbuffermap<int, int, C>>(by, c, d);
}

void element_requirements() {
    vibes::fastfastmap<int, std::unique_ptr<int>> m;
    for (int i = 0; i < 1000; ++i) CHECK(m.try_emplace(i * 7 % 1000, std::make_unique<int>(i)));
    CHECK(**m.find(7) == 1);
    auto owned = std::make_unique<int>(1);
    CHECK(!m.try_emplace(7, std::move(owned)) && owned);
    vibes::fastset<std::unique_ptr<int>> s;
    CHECK(s.insert(std::make_unique<int>(3)).second && **s.begin() == 3);
    vibes::fastset<std::string, std::less<>> t{"b", "a", "b"};
    CHECK(t.size() == 2 && t.contains("a") && *t.find(std::string_view("b")) == "b" && t.find("c") == t.end());
    // Lists of elements, and not one string made from two pointers.
    t.insert({"c", "d"});
    CHECK(t.size() == 4 && t.contains("d"));
    vibes::fastfastset<std::string> bare;
    bare.insert({"c", "d"});
    CHECK(bare.size() == 2);
    vibes::fastmap<std::string, std::string> words;
    words.insert({{"a", "b"}, {"c", "d"}}), words.insert({"e", "f"});
    CHECK(words.size() == 3 && words.at("c") == "d");
    vibes::fastfastmap<std::string, std::string> bare_words;
    bare_words.insert({{"a", "b"}, {"c", "d"}});
    CHECK(bare_words.size() == 2);
    std::vector<int> v{3, 1, 2, 3};
    vibes::fastset<int> d(v.begin(), v.end());
    CHECK(d.size() == 3 && *d.begin() == 1 && d.begin().operator->().value == 1);
    std::copy(v.begin(), v.end(), std::inserter(d, d.end()));
    vibes::fastmap<std::string, std::unique_ptr<int>> n; // Neither keys nor values are copied here.
    CHECK(n.emplace("a", std::make_unique<int>(1)).second && n.emplace(std::pair(std::string("b"), std::make_unique<int>(2))).second);
    CHECK(!n.emplace("b", nullptr).second && *n.at("b") == 2 && n.rbegin()->first == "b");
    CHECK(std::as_const(n).rbegin()->first == "b" && std::as_const(n).crend() == n.crend());
    std::map<int, int> from{{1, 2}, {3, 4}};
    vibes::fastmap<int, int> to;
    std::copy(from.begin(), from.end(), std::inserter(to, to.end()));
    CHECK(to.size() == 2 && to.at(3) == 4 && to.emplace(from.begin()->first, 9).first->second == 2);
    CHECK(d.size() == 3 && *std::ranges::find(d, 2) == 2 && std::ranges::distance(d) == 3);
}

// Taking the address of a key must not compile, for small keys or large ones.
template<class S>
concept gives_address = requires(S s) { &*s.begin(); };
static_assert(!gives_address<vibes::fastset<int>>);
#if !defined(_MSC_VER) || defined(__clang__) // MSVC gives the address of any temporary object of a class.
static_assert(!gives_address<vibes::fastset<std::string>> && !gives_address<vibes::fastmap<int, int>>);
#endif
static_assert(std::is_same_v<decltype(*vibes::fastset<int>().begin()), int>);
static_assert(std::bidirectional_iterator<vibes::fastset<int>::iterator> && std::bidirectional_iterator<vibes::fastset<std::string>::iterator>);
template<class S>
concept has_iterators = requires(S s) { s.begin(); };
static_assert(!std::is_same_v<vibes::fastwriteset<int>, vibes::fastwriteset<int, std::greater<>>> && !has_iterators<vibes::fastwriteset<int>>);
static_assert(!has_iterators<vibes::fastfastset<int>> && !has_iterators<vibes::fastfastmap<int, int>>);

// What the searches return can be tested and followed, but it is no pointer into
// a sorted array: the next key may be in another leaf.
template<class P>
concept steps = requires(P p) { ++p; } || requires(P p) { p++; } || requires(P p) { --p; } || requires(P p) { p--; } ||
                requires(P p) { p += 1; } || requires(P p) { p + 1; } || requires(P p) { p - 1; } || requires(P p) { p - p; } ||
                requires(P p) { p[0]; } || requires(P p) { p < p; } || std::is_convertible_v<P, const void*>;
template<class P>
constexpr bool only_points = !steps<P> && std::is_constructible_v<bool, P> && !std::is_convertible_v<P, bool> && requires(P p) { *p; p == nullptr; p == p; };
static_assert(steps<const int*>); // The concept does notice pointers.
template<class S>
constexpr bool set_results = only_points<decltype(std::declval<S&>().find(1))> && only_points<decltype(std::declval<S&>().lower_bound(1))> &&
                             only_points<decltype(std::declval<S&>().upper_bound(1))> && only_points<decltype(std::declval<S&>().first())> &&
                             only_points<decltype(std::declval<S&>().last())>;
static_assert(set_results<vibes::fastfastset<int>> && set_results<const vibes::fastfastset<int>>);
template<class E>
constexpr bool entry_points = !steps<E> && only_points<decltype(E::key)> && only_points<decltype(E::value)>;
template<class M>
constexpr bool map_results = only_points<decltype(std::declval<M&>().find(1))> && entry_points<decltype(std::declval<M&>().lower_bound(1))> &&
                             entry_points<decltype(std::declval<M&>().upper_bound(1))> && entry_points<decltype(std::declval<M&>().first())> &&
                             entry_points<decltype(std::declval<M&>().last())>;
static_assert(map_results<vibes::fastfastmap<int, int>> && map_results<const vibes::fastfastmap<int, int>>);
static_assert(std::is_same_v<decltype(*std::declval<vibes::fastfastmap<int, int>&>().find(1)), int&>);
static_assert(std::is_same_v<decltype(*std::declval<const vibes::fastfastmap<int, int>&>().find(1)), const int&>);
static_assert(std::is_same_v<decltype(*std::declval<vibes::fastfastset<int>&>().find(1)), const int&>);
static_assert(std::is_convertible_v<vibes::found<int>, vibes::found<const int>> && !std::is_convertible_v<vibes::found<const int>, vibes::found<int>>);

} // namespace

// Splitting nodes copies keys, but must not assign them.
struct fixed_key {
    const int v;
    friend bool operator<(const fixed_key& a, const fixed_key& b) { return a.v < b.v; }
};
void fixed_keys() {
    vibes::fastset<fixed_key> s;
    for (int i = 0; i < 20000; ++i) s.insert(fixed_key{i * 7919 % 20000});
    int next = 0;
    for (const fixed_key& k : s) CHECK(k.v == next++);
    CHECK(next == 20000);
}

int main() {
    if constexpr (in_part(0)) {
        sets<int, std::less<int>>(1);
        sets<int, std::greater<int>>(11);
        sets<signed char, std::less<>>(21);
        sets<std::uint64_t, std::less<std::uint64_t>>(31);
        sets<std::int64_t, std::greater<>>(41);
        sets<unsigned short, std::greater<>>(45);
    }
    if constexpr (in_part(1)) {
        sets<float, std::less<float>>(51);
        sets<double, std::greater<double>>(61);
        sets<std::string, std::less<std::string>>(71);
        sets<std::string, std::greater<>>(81);
        sets<pair_key, by_b_then_a>(91);
        sets<large_key, std::less<large_key>>(101);
        sets<int, stateful>(111, stateful{1009});
    }
    if constexpr (in_part(2)) {
        maps<int, std::less<int>>(1);
        maps<std::string, std::less<>>(2);
        maps<large_key, std::less<large_key>>(3);
        maps<pair_key, by_b_then_a>(4);
    }
    if constexpr (in_part(3)) {
        fixed_keys();
        loops();
        nearby();
        exceptions();
        sets<int, std::less<int>, vibes::fastwriteset<int>>(121);
        sets<double, std::greater<>, vibes::fastwriteset<double, std::greater<>>>(131);
        sets<std::string, std::less<std::string>, vibes::fastwriteset<std::string>>(141, {}, 10000);
        maps<int, std::less<int>, vibes::fastwritemap<int, std::string>>(5);
        assign_lists(directed(-1));
        assign_lists(&downwards);
        element_requirements();
        first_bytes();
        own_order_texts<vibes::fastset>();
        short_texts<vibes::fastset, std::less<>>();
        short_texts<vibes::fastset, std::greater<std::string>>();
    }
}
