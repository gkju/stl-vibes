// vibes::set and vibes::map against std::set and std::map.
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

// Replay random operations on both sets. Every surviving element's address and
// iterator is kept from insertion and checked against the model throughout.
template<class K, class C>
void differential(std::uint64_t seed, C comp = {}, int steps = 40000) {
    using set = vibes::set<K, C>;
    set s(comp);
    std::set<K, C> model(comp);
    struct saved { const K* address; typename set::iterator it; };
    std::map<K, saved, C> alive(comp);
    std::mt19937_64 rng(seed);
    const auto end_from_start = s.end();
    const auto agree = [&](const typename set::iterator& it, const typename std::set<K, C>::iterator& m) {
        CHECK((it == s.end()) == (m == model.end()));
        if (m != model.end()) CHECK(*it == *m);
    };
    for (int step = 0; step < steps; ++step) {
        // Phases of growth and shrinkage take the tree through every height.
        const bool growing = step / (steps / 6 + 1) % 2 == 0;
        const K k = make_key<K>(rng());
        const int op = static_cast<int>(rng() % 100);
        if (op < (growing ? 60 : 15)) {
            const auto m = model.insert(k);
            std::pair<typename set::iterator, bool> r;
            switch (rng() % 4) {
            case 0: r = s.insert(k); break;
            case 1: r = s.emplace(K(k)); break;
            default: {
                // Good hint, or an arbitrary valid one.
                const auto before = s.size();
                auto hint = rng() % 2 ? s.lower_bound(k) : s.lower_bound(make_key<K>(rng()));
                r.first = s.insert(hint, k);
                r.second = s.size() != before;
            }
            }
            CHECK(r.second == m.second);
            agree(r.first, m.first);
            if (r.second) alive.emplace(k, saved{&*r.first, r.first});
        } else if (op < (growing ? 70 : 60)) {
            CHECK(s.erase(k) == model.erase(k));
            alive.erase(k);
        } else if (op < (growing ? 75 : 85) && !model.empty()) {
            const auto m = model.lower_bound(k);
            if (m != model.end()) {
                const K gone = *m;
                const auto kept = alive.find(gone);
                const auto next = s.erase(kept->second.it); // An iterator from long ago.
                alive.erase(kept);
                agree(next, model.erase(m));
            }
        } else if (op == 90 && !growing) {
            K other = make_key<K>(rng());
            const auto lo = model.lower_bound(comp(other, k) ? other : k);
            auto hi = lo;
            for (int i = static_cast<int>(rng() % 200); i > 0 && hi != model.end(); --i) ++hi;
            const auto slo = lo == model.end() ? s.end() : alive.at(*lo).it;
            const auto shi = hi == model.end() ? s.end() : alive.at(*hi).it;
            for (auto i = lo; i != hi; ++i) alive.erase(*i);
            agree(s.erase(slo, shi), model.erase(lo, hi));
        } else {
            agree(s.find(k), model.find(k));
            agree(s.lower_bound(k), model.lower_bound(k));
            agree(s.upper_bound(k), model.upper_bound(k));
            const auto [a, b] = s.equal_range(k);
            const auto [c, d] = model.equal_range(k);
            agree(a, c);
            agree(b, d);
            CHECK(s.count(k) == model.count(k) && s.contains(k) == model.contains(k));
        }
        CHECK(s.size() == model.size());
        if (step % 97 == 0 || step + 1 == steps) {
            check_tree(s);
            same(s, model);
            auto m = model.begin();
            for (auto& [key, kept] : alive) {
                CHECK(&*kept.it == kept.address && *kept.address == *m);
                // Both neighbours, starting from the old position.
                auto next = kept.it, prev = kept.it;
                agree(++next, std::next(m));
                if (m != model.begin()) CHECK(*--prev == *std::prev(m));
                ++m;
            }
            CHECK(end_from_start == s.end());
            if (!model.empty()) {
                auto last = end_from_start;
                CHECK(*--last == *model.rbegin());
            }
        }
    }
    s.erase(s.begin(), s.end());
    check_tree(s);
    CHECK(s.empty() && s.begin() == s.end());
}

// Erasing everything through begin(), the back, and the middle.
void drains() {
    using set = vibes::set<int>;
    for (int order = 0; order < 4; ++order) {
        set s;
        for (int i = 0; i < 20000; ++i) s.insert(order % 2 ? i : 19999 - i);
        check_tree(s);
        int expected = 20000;
        while (!s.empty()) {
            const auto it = order < 2 ? s.begin() : std::prev(s.end());
            CHECK(*it == (order < 2 ? 20000 - expected : expected - 1));
            const auto next = s.erase(it);
            CHECK(next == (order < 2 ? s.begin() : s.end()));
            if (--expected % 512 == 0) check_tree(s);
        }
        const auto [it, inserted] = s.insert(5);
        CHECK(inserted && s.size() == 1);
        CHECK(it == s.begin() && it != s.end() && *it == 5);
    }
}

void lifetimes() {
    using set = vibes::set<std::string>;
    set a, b;
    for (int i = 0; i < 3000; ++i) (i % 2 ? a : b).insert(std::to_string(i * 7919));
    const std::set<std::string> ma(a.begin(), a.end()), mb(b.begin(), b.end());
    std::vector<std::pair<const std::string*, set::iterator>> kept;
    for (auto it = a.begin(); it != a.end(); ++it) kept.emplace_back(&*it, it);
    const auto check_kept = [&](const set& owner) {
        std::size_t i = 0;
        for (auto it = owner.begin(); it != owner.end(); ++it, ++i) CHECK(&*it == kept[i].first && it == kept[i].second);
        CHECK(i == kept.size());
        auto last = kept.back().second;
        CHECK(++last == owner.end());
        CHECK(*--last == *owner.rbegin());
    };
    swap(a, b);
    check_kept(b);
    same(a, mb);
    set c(std::move(b));
    check_kept(c);
    CHECK(b.empty() && b.begin() == b.end());
    b.insert("again");
    CHECK(b.size() == 1);
    b = std::move(c);
    check_kept(b);
    check_tree(b);
    c = b;
    same(c, ma);
    CHECK(c == b && !(c < b) && &*c.begin() != &*b.begin());
    c.insert("!");
    CHECK(c != b && c < b && (c <=> b) < 0);
    c = {"x", "y", "x"};
    CHECK(c.size() == 2);
    c = std::as_const(c);
    CHECK(c.size() == 2);
    set d(c);
    same(d, c);
    set e;
    swap(d, e);
    CHECK(d.empty() && d.begin() == d.end() && e.size() == 2);
    for (int i = 0; i < 1000; ++i) e.insert(std::string(static_cast<std::size_t>(i % 90), 'q'));
    check_tree(e);
}

struct move_only {
    int v;
    explicit move_only(int x) : v(x) {}
    move_only(move_only&& o) noexcept : v(std::exchange(o.v, -1)) {}
    friend bool operator<(const move_only& a, const move_only& b) { return a.v < b.v; }
};
struct pinned { // Neither copyable nor movable.
    int v;
    explicit pinned(int x) : v(x) {}
    pinned(const pinned&) = delete;
    friend bool operator<(const pinned& a, const pinned& b) { return a.v < b.v; }
};

void element_requirements() {
    vibes::set<move_only> m;
    vibes::set<pinned> p;
    for (int i = 0; i < 1000; ++i) {
        move_only k(i * 37 % 500);
        CHECK(m.insert(std::move(k)).second == (i < 500));
        CHECK(k.v == (i < 500 ? -1 : i * 37 % 500)); // A duplicate is not moved from.
        CHECK(p.emplace(i * 37 % 500).second == (i < 500));
    }
    CHECK(m.size() == 500 && p.size() == 500 && p.begin()->v == 0);
    vibes::set<std::unique_ptr<int>> u;
    u.insert(std::make_unique<int>(3));
    CHECK(**u.begin() == 3);
    auto taken = std::move(u);
    CHECK(taken.size() == 1);
}

// A plain key that is copied into the nodes, but can't be asked for its address with &.
struct hides_address {
    int v;
    void operator&() const = delete;
    friend bool operator<(hides_address a, hides_address b) { return a.v < b.v; }
};
void unusual_types() {
    vibes::set<hides_address> s;
    vibes::map<int, int&> m;
    int values[2000]{};
    for (int i = 0; i < 2000; ++i) {
        CHECK(s.insert(hides_address{i * 7 % 2000}).second);
        CHECK(m.emplace(i * 7 % 2000, values[i * 7 % 2000]).second);
    }
    const auto copy = s;
    CHECK(copy.size() == 2000 && copy.begin()->v == 0);
    for (int i = 0; i < 2000; ++i) CHECK(copy.contains(hides_address{i}) && std::addressof(m.at(i)) == values + i);
    CHECK(m.insert({5, values[7]}).first->second == values[5]);
}

// Assigning a pair with a reference writes to what it refers to, and none can be made without
// a value. Nodes copy such small keys. std copies elements, but never assigns them.
template<class S>
void keys_with_references() {
    std::vector<int> cells(20000);
    for (int i = 0; i < 20000; ++i) cells[i] = i;
    const auto same = [&] { for (int i = 0; i < 20000; ++i) if (cells[i] != i) return false; return true; };
    S s;
    for (int i = 0; i < 20000; ++i) s.insert({cells[i * 7919 % 20000], i});
    CHECK(s.size() == 20000 && same());
    CHECK(S(s).size() == 20000);
    for (int i = 0; i < 19990; ++i) s.erase(s.begin());
    const S few = s; // From a tree.
    const S again = few; // From the small form.
    int next = 19990;
    for (const auto& k : again) CHECK(&k.first == &cells[next++]);
    CHECK(next == 20000 && same());
}

struct decade {
    using is_transparent = void;
    static int of(int k) { return k / 10; }
    struct key { int d; };
    bool operator()(int a, int b) const { return a < b; }
    bool operator()(key a, int b) const { return a.d < of(b); }
    bool operator()(int a, key b) const { return of(a) < b.d; }
};

// Convert to text, but compare with strings in their own way.
struct start_of { // Equal to all strings that start with it.
    std::string_view s;
    operator std::string_view() const { return s; }
    friend bool operator<(const start_of& a, const std::string& b) { return a.s < std::string_view(b).substr(0, a.s.size()); }
    friend bool operator<(const std::string& a, const start_of& b) { return std::string_view(a).substr(0, b.s.size()) < b.s; }
};
struct any_case { // For keys in lower case.
    std::string s;
    operator std::string_view() const { return s; }
    std::string low() const {
        std::string r = s;
        for (char& c : r) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
        return r;
    }
    friend bool operator<(const any_case& a, const std::string& b) { return a.low() < b; }
    friend bool operator<(const std::string& a, const any_case& b) { return a < b.low(); }
};

template<class S, class M, class Q>
void own_text(const S& s, const M& m, const Q& q) {
    const auto at = [&](auto it) { return std::distance(s.begin(), it); };
    const auto lo = std::distance(m.begin(), m.lower_bound(q)), hi = std::distance(m.begin(), m.upper_bound(q));
    CHECK(at(s.lower_bound(q)) == lo && at(s.upper_bound(q)) == hi);
    CHECK(s.count(q) == static_cast<std::size_t>(hi - lo) && s.contains(q) == (lo < hi));
    const auto [a, b] = s.equal_range(q);
    CHECK(at(a) == lo && at(b) == hi);
    const auto it = s.find(q);
    CHECK(lo < hi ? it != s.end() && at(it) >= lo && at(it) < hi : it == s.end());
}

void own_texts(int n) {
    using str = std::string;
    vibes::set<str, std::less<>> s;
    vibes::multiset<str, std::less<>> t;
    std::set<str, std::less<>> m;
    std::multiset<str, std::less<>> mm;
    for (int i = 0; i < n; ++i) {
        const str k = "/files/project/" + std::to_string(i % 7) + "/file" + std::to_string(i / 2);
        s.insert(k), t.insert(k), m.insert(k), mm.insert(k);
    }
    for (const std::string_view q : {"", "/", "/files", "/files/project/", "/files/project/3", "/files/project/3/file1", "/files/project/9", "/a", "/files/a/long/one", "z"}) {
        own_text(s, m, start_of{q});
        own_text(t, mm, start_of{q});
    }
    for (const char* q : {"/FILES/project/0/file0", "/files/PROJECT/1/file0", "/FILES/PROJECT/3/FILE12", "/FILES", "Z", ""}) {
        own_text(s, m, any_case{q});
        own_text(t, mm, any_case{q});
    }
}

void transparent() {
    vibes::set<int, decade> s;
    for (int i = 0; i < 5000; ++i) s.insert(i * 7 % 5000);
    for (int d = 0; d < 500; d += 3) {
        CHECK(s.count(decade::key{d}) == 10 && s.contains(decade::key{d}));
        CHECK(*s.lower_bound(decade::key{d}) == d * 10);
        const auto up = s.upper_bound(decade::key{d});
        CHECK(d == 499 ? up == s.end() : *up == d * 10 + 10);
    }
    CHECK(s.find(decade::key{500}) == s.end());
    vibes::set<int, std::less<>> n;
    for (int i = -3000; i < 3000; ++i) n.insert(i * 2);
    for (int i = -5000; i < 5000; i += 7) {
        CHECK(n.contains(static_cast<long long>(i)) == (i % 2 == 0));
        CHECK(*n.lower_bound(i + 0.5) == (i + 2) / 2 * 2 - (i < -1 && i % 2 ? 2 : 0));
    }
    vibes::set<std::string, std::less<>> t;
    for (int i = 0; i < 2000; ++i) t.insert("shared-prefix-" + std::to_string(i));
    CHECK(t.contains("shared-prefix-77") && t.contains(std::string_view("shared-prefix-1999")) && !t.contains("shared"));
    for (const int n : {1, 3, 20, 48, 49, 200, 5000}) own_texts(n);
}

// Throws on the n-th comparison, copy or allocation, then checks that a failed
// insertion changed nothing and leaked nothing.
int budget = -1;
int live_objects = 0;
long live_bytes = 0;
void spend() { if (budget >= 0 && budget-- == 0) throw std::runtime_error("injected"); }

struct fragile {
    int v;
    explicit fragile(int x) : v(x) { spend(); ++live_objects; }
    fragile(const fragile& o) : v(o.v) { spend(); ++live_objects; }
    ~fragile() { --live_objects; }
    friend bool operator<(const fragile& a, const fragile& b) { spend(); return a.v < b.v; }
};
template<class T>
struct counting {
    using value_type = T;
    int id = 0;
    counting(int i = 0) : id(i) {}
    template<class U> counting(const counting<U>& o) : id(o.id) {}
    T* allocate(std::size_t n) {
        spend();
        live_bytes += static_cast<long>(n * sizeof(T));
        return std::allocator<T>().allocate(n);
    }
    void deallocate(T* p, std::size_t n) {
        live_bytes -= static_cast<long>(n * sizeof(T));
        std::allocator<T>().deallocate(p, n);
    }
    friend bool operator==(const counting&, const counting&) = default;
};

void exceptions() {
    {
        using set = vibes::set<fragile, std::less<fragile>, counting<fragile>>;
        set s;
        std::set<int> model;
        std::mt19937 rng(5);
        int failures = 0;
        for (int i = 0; i < 6000; ++i) {
            budget = -1;
            const fragile k(static_cast<int>(rng() % 5000));
            const auto hint = i % 3 ? s.end() : s.lower_bound(k);
            budget = static_cast<int>(rng() % 24);
            try {
                if (i % 2) s.insert(hint, k);
                else s.emplace(k.v);
                budget = -1;
                model.insert(k.v);
            } catch (const std::runtime_error&) {
                budget = -1;
                ++failures;
            }
            if (i % 50 == 0) check_tree(s);
            CHECK(s.size() == model.size() && live_objects == static_cast<int>(model.size()) + 1);
        }
        CHECK(failures > 500);
        auto m = model.begin();
        for (const fragile& f : s) CHECK(f.v == *m++);
        for (int limit = 0; limit < 400; limit += 13) {
            budget = limit;
            try { set copy(s); CHECK(false); } catch (const std::runtime_error&) {}
            budget = -1;
            CHECK(live_objects == static_cast<int>(model.size()));
        }
    }
    CHECK(live_objects == 0 && live_bytes == 0);
}

void allocators() {
    using set = vibes::set<std::string, std::less<std::string>, counting<std::string>>;
    {
        set a(counting<std::string>(1)), b(counting<std::string>(2));
        for (int i = 0; i < 500; ++i) a.insert(std::to_string(i));
        const std::set<std::string> model(a.begin(), a.end());
        b = std::move(a); // Unequal allocators, so the elements are moved one by one.
        same(b, model);
        CHECK(a.empty() && b.get_allocator().id == 2);
        const auto* first = &*b.begin();
        set c(std::move(b), counting<std::string>(2));
        CHECK(&*c.begin() == first);
        set d(std::move(c), counting<std::string>(3));
        CHECK(&*d.begin() != first);
        same(d, model);
        set e(d, counting<std::string>(4));
        same(e, model);
    }
    CHECK(live_bytes == 0);
    std::pmr::monotonic_buffer_resource pool;
    vibes::set<int, std::less<int>, std::pmr::polymorphic_allocator<int>> p(&pool);
    for (int i = 0; i < 1000; ++i) p.insert(i);
    CHECK(p.size() == 1000 && p.get_allocator().resource() == &pool);
}

// Sorted input must take a linear number of comparisons, and so must hints.
long comparisons = 0;
struct tallied {
    bool operator()(int a, int b) const { ++comparisons; return a < b; }
};
void complexity() {
    std::vector<int> sorted(100000);
    for (int i = 0; i < 100000; ++i) sorted[static_cast<std::size_t>(i)] = i * 2;
    comparisons = 0;
    vibes::set<int, tallied> s(sorted.begin(), sorted.end());
    CHECK(comparisons <= 100000);
    comparisons = 0;
    auto hint = s.find(100000);
    const long lookup = comparisons;
    CHECK(lookup <= 24);
    comparisons = 0;
    s.erase(s.begin(), hint);
    CHECK(s.size() == 50000);
    for (int i = 0; i < 1000; ++i) hint = s.erase(hint);
    CHECK(comparisons == 0);
    s.insert(hint, 101999);
    CHECK(comparisons <= 2);
    CHECK(vibes::erase_if(s, [](int x) { return x % 4 == 0; }) == 24500);
    check_tree(s);
}


// The map has the same tree, so this covers what only maps have.
template<class K, class C>
void map_differential(std::uint64_t seed, C comp = {}, int steps = 20000) {
    using map = vibes::map<K, std::string, C>;
    map s(comp);
    std::map<K, std::string, C> model(comp);
    std::map<K, std::pair<std::string*, typename map::iterator>, C> alive(comp);
    std::mt19937_64 rng(seed);
    for (int step = 0; step < steps; ++step) {
        const bool growing = step / (steps / 6 + 1) % 2 == 0;
        const K k = make_key<K>(rng());
        std::string v = std::to_string(rng() % 1000) + (rng() % 2 ? " and more than fits in place" : "");
        const auto hint = [&] { return rng() % 2 ? s.lower_bound(k) : s.lower_bound(make_key<K>(rng())); };
        const int op = static_cast<int>(rng() % 100);
        if (op < (growing ? 70 : 20)) {
            const bool there = model.count(k) != 0;
            typename map::iterator it;
            switch (rng() % 9) {
            case 0: s[k] = v; model[k] = v; it = s.find(k); break;
            case 1: it = s.insert({k, v}).first; model.insert({k, v}); break;
            case 2: it = s.emplace(k, v).first; model.emplace(k, v); break;
            case 3: it = s.try_emplace(k, 3, 'x').first; model.try_emplace(k, 3, 'x'); break;
            case 4: it = s.insert_or_assign(k, v).first; model.insert_or_assign(k, v); break;
            case 5: it = s.insert_or_assign(hint(), k, v); model.insert_or_assign(k, v); break;
            case 6: it = s.try_emplace(hint(), K(k), v); model.try_emplace(k, v); break;
            case 7: it = s.emplace_hint(hint(), std::piecewise_construct, std::forward_as_tuple(k), std::forward_as_tuple(v)); model.emplace(k, v); break;
            default: it = s.insert(hint(), std::pair<K, std::string>(k, v)); model.insert({k, v}); break;
            }
            if (!there) alive.emplace(k, std::pair(&it->second, it));
            CHECK(it == s.find(k) && &it->second == alive.at(k).first && it->second == model.at(k));
        } else if (op < 90) {
            const auto m = model.lower_bound(k);
            if (rng() % 2 || m == model.end()) {
                CHECK(s.erase(k) == model.erase(k));
                alive.erase(k);
            } else {
                const K gone = m->first;
                const auto next = model.erase(m);
                const auto it = s.erase(alive.at(gone).second);
                CHECK((it == s.end()) == (next == model.end()) && (it == s.end() || *it == *next));
                alive.erase(gone);
            }
        } else if (const auto it = s.lower_bound(k); it != s.end()) {
            it->second += "!";
            model.lower_bound(k)->second += "!";
            CHECK(s.at(it->first) == std::as_const(s).find(it->first)->second);
        }
        CHECK(s.size() == model.size());
        if (step % 97 == 0) {
            check_tree(s);
            same(s, model);
            for (auto& [key, kept] : alive) CHECK(&kept.second->second == kept.first && kept.second->first == key);
        }
    }
    bool threw = false;
    try { map().at(make_key<K>(1)); } catch (const std::out_of_range&) { threw = true; }
    CHECK(threw);
    map copy(s), taken(std::move(s));
    CHECK(copy == taken && s.empty() && (copy <=> taken) == 0);
    copy.begin()->second += "z";
    CHECK(copy != taken && copy > taken);
    typename map::const_iterator c = copy.begin();
    CHECK(c == copy.cbegin() && c == copy.begin());
    const auto wanted = [](const auto& v) { return v.second.size() % 2 == 0; };
    const std::size_t lost = wanted(*taken.begin()) && !wanted(*copy.begin()); // Its value was changed above.
    const std::size_t extra = !wanted(*taken.begin()) && wanted(*copy.begin());
    CHECK(erase_if(copy, wanted) - extra == static_cast<std::size_t>(std::count_if(taken.begin(), taken.end(), wanted)) - lost);
    check_tree(copy);
    for (const auto& v : copy) CHECK(!wanted(v));
    copy = {{make_key<K>(5), "a"}, {make_key<K>(5), "b"}};
    CHECK(copy.size() == 1 && copy.begin()->second == "a");
    swap(copy, taken);
    CHECK(taken.size() == 1 && copy.size() == model.size());
}

struct pinned_value {
    int v;
    pinned_value(int x) : v(x) {}
    pinned_value(const pinned_value&) = delete;
};
void map_requirements() {
    vibes::map<int, pinned_value> p;
    for (int i = 0; i < 300; ++i) CHECK(p.try_emplace(i * 7 % 300, i).second);
    CHECK(p.at(7).v == 1 && p.size() == 300);
    vibes::map<int, std::unique_ptr<int>> u;
    auto owned = std::make_unique<int>(5);
    CHECK(u.try_emplace(1, std::move(owned)).second && !owned);
    owned = std::make_unique<int>(6);
    CHECK(!u.try_emplace(1, std::move(owned)).second && owned); // Not moved from.
    CHECK(!u.insert_or_assign(1, std::move(owned)).second && *u[1] == 6);
    vibes::map<std::string, int, std::less<>> t{{"b", 2}, {"a", 1}};
    CHECK(t.find("a")->second == 1 && t.contains(std::string_view("b")) && !t.contains("c"));
    vibes::map<int, int> r;
    for (int i = 0; i < 1000; ++i) r[i] = -i;
    auto rest = r.erase(r.find(100), r.find(900));
    CHECK(rest->first == 900 && r.size() == 200 && std::prev(rest)->second == -99);
    check_tree(r);
    rest = r.erase(r.cbegin(), r.cend());
    CHECK(rest == r.end() && r.empty() && !r[5] && r.size() == 1);
    const vibes::map deduced(t.begin(), t.end());
    static_assert(std::is_same_v<decltype(deduced), const vibes::map<std::string, int>>);
    CHECK(deduced.at("b") == 2);
}

template<class S>
concept has_nodes = requires(S s) { s.extract(s.begin()); };
static_assert(std::bidirectional_iterator<vibes::set<int>::iterator>);
static_assert(std::bidirectional_iterator<vibes::map<int, int>::iterator>);
static_assert(std::is_same_v<decltype(*vibes::set<int>().begin()), const int&>);
static_assert(std::is_same_v<decltype(*vibes::map<int, int>().begin()), std::pair<const int, int>&>);
static_assert(has_nodes<vibes::set<int>> && has_nodes<vibes::map<int, int>>);
static_assert(std::is_nothrow_move_constructible_v<vibes::set<int>> && std::is_nothrow_move_constructible_v<vibes::map<int, int>>);
static_assert(std::is_convertible_v<vibes::map<int, int>::iterator, vibes::map<int, int>::const_iterator>);
static_assert(!std::is_convertible_v<vibes::map<int, int>::const_iterator, vibes::map<int, int>::iterator>);

} // namespace

int main() {
    if constexpr (in_part(0)) {
        differential<int, std::less<int>>(1);
        differential<int, std::greater<int>>(11);
        differential<signed char, std::less<>>(21);
        differential<std::uint64_t, std::less<std::uint64_t>>(31);
        differential<std::int64_t, std::greater<>>(41);
        differential<short, std::less<short>>(45);
    }
    if constexpr (in_part(1)) {
        differential<float, std::less<float>>(51);
        differential<double, std::greater<double>>(61);
        differential<std::string, std::less<std::string>>(71);
        differential<std::string, std::greater<>>(81);
        differential<pair_key, by_b_then_a>(91);
        differential<large_key, std::less<large_key>>(101);
        differential<int, stateful>(111, stateful{1009});
    }
    if constexpr (in_part(2)) {
        map_differential<int, std::less<int>>(1);
        map_differential<std::string, std::less<>>(2);
        map_differential<large_key, std::less<large_key>>(3);
        map_requirements();
    }
    if constexpr (in_part(3)) {
        drains();
        lifetimes();
        element_requirements();
        unusual_types();
        keys_with_references<vibes::set<std::pair<int&, int>>>();
        keys_with_references<vibes::multiset<std::pair<int&, int>>>();
        transparent();
        exceptions();
        allocators();
        complexity();
        own_order_texts<vibes::set>();
        short_texts<vibes::set, std::less<>>();
        short_texts<vibes::set, std::greater<std::string>>();
    }
}
