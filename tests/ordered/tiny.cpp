// Containers around the sizes where they change form: every step from empty to a
// tree and back, for all five kinds of container.
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include "keys.hpp"

#include <cstdlib>
#include <map>
#include <memory>
#include <new>
#include <random>
#include <set>
#include <stdexcept>
#include <vector>

// Lets only so many more allocations succeed, or all with -1.
static long allowed_news = -1;
#if defined(__GNUC__)
[[gnu::noinline]]
#endif
void* operator new(std::size_t n) {
    if (allowed_news == 0) throw std::bad_alloc();
    if (allowed_news > 0) --allowed_news;
    if (void* p = std::malloc(n)) return p;
    throw std::bad_alloc();
}
#if defined(__GNUC__)
[[gnu::noinline]]
#endif
void operator delete(void* p) noexcept { std::free(p); }
#if defined(__GNUC__)
[[gnu::noinline]]
#endif
void operator delete(void* p, std::size_t) noexcept { std::free(p); }

namespace {

struct alignas(64) wide {
    int v;
    friend bool operator<(const wide& a, const wide& b) { return a.v < b.v; }
    friend bool operator==(const wide& a, const wide& b) { return a.v == b.v; }
};

// Counts what is allocated, and can refuse.
struct account {
    long bytes = 0, blocks = 0, allowed = -1;
};
template<class T>
struct counting {
    using value_type = T;
    using propagate_on_container_move_assignment = std::true_type;
    using propagate_on_container_swap = std::true_type;
    account* to;
    explicit counting(account& a) : to(&a) {}
    template<class U> counting(const counting<U>& o) : to(o.to) {}
    T* allocate(std::size_t n) {
        if (to->allowed == 0) throw std::bad_alloc();
        if (to->allowed > 0) --to->allowed;
        to->bytes += static_cast<long>(n * sizeof(T));
        ++to->blocks;
        return std::allocator<T>().allocate(n);
    }
    void deallocate(T* p, std::size_t n) {
        to->bytes -= static_cast<long>(n * sizeof(T));
        --to->blocks;
        std::allocator<T>().deallocate(p, n);
    }
    friend bool operator==(const counting& a, const counting& b) { return a.to == b.to; }
};

template<class K>
K key(int i) {
    if constexpr (std::is_same_v<K, std::string>) return (i % 3 ? "shared prefix " : "") + std::to_string(i * 7919 % 10007);
    else if constexpr (std::is_same_v<K, wide>) return {i * 7919 % 10007};
    else if constexpr (std::is_same_v<K, pair_key>) return {i % 5, i};
    else if constexpr (std::is_same_v<K, large_key>) return {i * 7919 % 10007, 1, 2, 3, 4};
    else return static_cast<K>(i * 7919 % 10007);
}

template<class Set, class Model>
void equal(const Set& s, const Model& m) {
    check_tree(s);
    CHECK(s.size() == m.size() && s.empty() == m.empty());
    auto i = m.begin();
    if constexpr (requires { s.begin(); }) {
        for (auto it = s.begin(); it != s.end(); ++it, ++i) CHECK(*it == *i);
        CHECK(i == m.end());
        auto it = s.end();
        while (i != m.begin()) CHECK(*--it == *--i);
        CHECK(it == s.begin());
    } else {
        s.for_each([&](const auto& k) { CHECK(k == *i++); });
        CHECK(i == m.end());
    }
}

// Every size up to 100: fill, copy, move, swap, compare, erase in several orders.
template<class Set, class K, class C>
void sizes() {
    std::mt19937 rng(7);
    for (int n = 0; n <= 100; n += n < 36 || (n > 45 && n < 51) ? 1 : 5) {
        Set s;
        std::set<K, C> m;
        for (int i = 0; i < n; ++i) {
            CHECK(!s.contains(key<K>(i)));
            s.insert(key<K>(i));
            s.insert(key<K>(i / 2)); // Already there.
            m.insert(key<K>(i));
            equal(s, m);
        }
        for (int i = 0; i < 2 * n + 2; ++i) {
            const K k = key<K>(i);
            CHECK(s.contains(k) == (m.count(k) != 0));
            const auto lo = m.lower_bound(k), hi = m.upper_bound(k);
            const auto same_place = [&](auto found, auto model) {
                const bool hit = model != m.end();
                if constexpr (requires { s.end(); }) CHECK((found != s.end()) == hit);
                else CHECK(static_cast<bool>(found) == hit);
                if (hit) CHECK(*found == *model);
            };
            same_place(s.find(k), m.find(k));
            same_place(s.lower_bound(k), lo);
            same_place(s.upper_bound(k), hi);
        }
        Set copy(s);
        equal(copy, m);
        CHECK(copy == s);
        copy.insert(key<K>(500));
        CHECK(!(copy == s));
        equal(s, m);
        Set moved(std::move(s));
        equal(moved, m);
        equal(s, std::set<K, C>());
        s.insert(key<K>(3)); // Still usable.
        CHECK(s.size() == 1 && s.contains(key<K>(3)));
        s.swap(moved);
        equal(s, m);
        CHECK(moved.size() == 1);
        moved = s;
        equal(moved, m);
        Set all(m.begin(), m.end());
        equal(all, m);
        std::vector<K> order(m.begin(), m.end());
        for (int way = 0; way < 3; ++way) {
            if (way == 1) std::reverse(order.begin(), order.end());
            if (way == 2) std::shuffle(order.begin(), order.end(), rng);
            Set t(s);
            auto left = m;
            for (const K& k : order) {
                CHECK(t.erase(k));
                CHECK(!t.erase(k));
                left.erase(k);
                equal(t, left);
            }
            for (const K& k : order) t.insert(k); // Fill what was emptied.
            equal(t, m);
        }
        if constexpr (requires { s.begin(); }) for (int from = 0; from < n; from += 1 + n / 12) for (int to = from; to <= n; to += 1 + n / 9) {
            Set t(s);
            auto left = m;
            const auto next = t.erase(std::next(t.begin(), from), std::next(t.begin(), to));
            const auto model = left.erase(std::next(left.begin(), from), std::next(left.begin(), to));
            CHECK(model == left.end() ? next == t.end() : *next == *model);
            equal(t, left);
            for (int i = 0; i < 3; ++i) { t.insert(key<K>(600 + i)); left.insert(key<K>(600 + i)); }
            equal(t, left);
        }
        s.clear();
        equal(s, std::set<K, C>());
    }
}

// Elements and iterators of vibes::set stay while the container changes form.
template<class K, class C>
void stable() {
    vibes::set<K, C> s;
    std::vector<std::pair<const K*, typename vibes::set<K, C>::iterator>> kept;
    const auto check = [&](const vibes::set<K, C>& owner) {
        for (auto& [address, it] : kept) {
            CHECK(&*it == address);
            CHECK(owner.find(*address) == it);
            auto next = it, before = it;
            CHECK(++next == owner.upper_bound(*address));
            if (it != owner.begin()) CHECK(--before == std::prev(owner.lower_bound(*address)));
        }
    };
    for (int i = 0; i < 80; ++i) {
        const auto [it, added] = s.insert(key<K>(i));
        CHECK(added);
        kept.emplace_back(&*it, it);
        check(s);
        vibes::set<K, C> other(std::move(s));
        check(other);
        s.swap(other);
        check(s);
        if (i % 7 == 6) { // Erase through an old iterator.
            const auto gone = kept[static_cast<std::size_t>(i / 2)];
            const auto next = std::next(gone.second);
            CHECK(s.erase(gone.second) == next);
            kept.erase(kept.begin() + i / 2 % static_cast<int>(kept.size()));
            kept.erase(std::remove_if(kept.begin(), kept.end(), [&](const auto& x) { return x.first == gone.first; }), kept.end());
            kept.clear();
            for (auto j = s.begin(); j != s.end(); ++j) kept.emplace_back(&*j, j);
        }
    }
    while (kept.size() > 1) { // Back down, always through iterators from the tree.
        s.erase(kept.back().second);
        kept.pop_back();
        check(s);
        check_tree(s);
    }
    s.erase(kept.back().second);
    kept.clear();
    check_tree(s);
    CHECK(s.empty() && s.begin() == s.end());
}

// Running out of memory at any point changes nothing, and nothing leaks.
template<class set>
void refused() {
    using K = typename set::key_type;
    using alloc = typename set::allocator_type;
    account a;
    for (int n = 0; n <= 70; ++n) {
        {
            set s{alloc(a)};
            for (int i = 0; i < n; ++i) s.insert(key<K>(i));
            std::set<K> m;
            for (int i = 0; i < n; ++i) m.insert(key<K>(i));
            for (int allowed = 0;; ++allowed) {
                a.allowed = allowed;
                bool threw = false;
                try { s.insert(key<K>(n)); } catch (const std::bad_alloc&) { threw = true; }
                a.allowed = -1;
                if (!threw) break;
                equal(s, m);
                CHECK(!s.contains(key<K>(n)));
            }
            m.insert(key<K>(n));
            equal(s, m);
            for (int allowed = 0;; ++allowed) {
                set t{alloc(a)};
                t.insert(key<K>(1));
                a.allowed = allowed;
                bool threw = false;
                try { set c(s); } catch (const std::bad_alloc&) { threw = true; }
                try { t = s; } catch (const std::bad_alloc&) { threw = true; }
                a.allowed = -1;
                check_tree(t);
                for (int i = 0; i <= n; ++i) if (t.contains(key<K>(i))) CHECK(!t.empty());
                t.insert(key<K>(900));
                CHECK(t.contains(key<K>(900)));
                check_tree(t);
                if (!threw) break;
            }
        }
        CHECK(a.bytes == 0 && a.blocks == 0);
    }
}

// Constructors that throw, at every size.
struct moody {
    static inline int left = -1;
    std::string v;
    moody(const std::string& s) : v(s) {}
    moody(const moody& o) : v(o.v) { if (left >= 0 && left-- == 0) throw std::runtime_error("no"); }
    moody(moody&&) noexcept = default;
    moody& operator=(const moody&) = default;
    friend bool operator<(const moody& a, const moody& b) { return a.v < b.v; }
    friend bool operator==(const moody& a, const moody& b) { return a.v == b.v; }
};
template<class Set>
void throwing() {
    for (int n = 0; n <= 70; ++n) {
        Set s;
        std::set<moody> m;
        for (int i = 0; i < n; ++i) { s.insert(moody(key<std::string>(i))); m.insert(moody(key<std::string>(i))); }
        const moody extra(key<std::string>(n));
        moody::left = 0;
        try { s.insert(extra); CHECK(false); } catch (const std::runtime_error&) {}
        moody::left = -1;
        equal(s, m);
        for (int after = 0; after < n; after += 1 + after / 3) {
            moody::left = after;
            try { Set c(s); CHECK(false); } catch (const std::runtime_error&) {}
            Set t;
            moody::left = after;
            try { t = s; CHECK(false); } catch (const std::runtime_error&) {}
            moody::left = -1;
            check_tree(t);
            t.insert(extra);
            CHECK(t.contains(extra));
        }
    }
}

template<class Map>
void maps() {
    for (int n = 0; n <= 70; ++n) {
        Map a;
        std::map<std::string, std::unique_ptr<int>> m;
        for (int i = 0; i < n; ++i) {
            a[key<std::string>(i)] = std::make_unique<int>(i);
            m[key<std::string>(i)] = std::make_unique<int>(i);
            check_tree(a);
        }
        for (int i = 0; i < n; ++i) CHECK(*a.at(key<std::string>(i)) == i);
        Map b(std::move(a));
        for (int i = 0; i < n; i += 2) CHECK(b.erase(key<std::string>(i)));
        check_tree(b);
        for (int i = 0; i < n; ++i) CHECK(b.contains(key<std::string>(i)) == (i % 2 == 1));
        for (int i = 1; i < n; i += 2) CHECK(*b.at(key<std::string>(i)) == i);
    }
}

// Iterators of fastset find their key again after any change of form.
void lazy() {
    vibes::fastset<int> s;
    std::vector<vibes::fastset<int>::iterator> kept;
    for (int i = 0; i < 80; ++i) {
        s.insert(key<int>(i));
        kept.push_back(s.find(key<int>(i)));
        for (int j = 0; j <= i; ++j) CHECK(*kept[static_cast<std::size_t>(j)] == key<int>(j));
    }
    for (int i = 79; i > 0; --i) {
        s.erase(kept.back());
        kept.pop_back();
        check_tree(s);
        for (int j = 0; j < i; ++j) CHECK(*kept[static_cast<std::size_t>(j)] == key<int>(j));
    }
    s.erase(s.begin(), s.end());
    CHECK(s.empty() && s.begin() == s.end());
}

// Many lookups in one call, in every form.
template<class S>
void counts() {
    using K = typename S::key_type;
    std::vector<K> all;
    for (int i = 0; i < 100; ++i) all.push_back(key<K>(i));
    S s;
    for (int n = 0; n < 100; ++n) {
        CHECK(s.count_present(all) == static_cast<std::size_t>(n) && s.count_present({}) == 0);
        s.insert(key<K>(n * 37 % 100));
    }
}

// Ranges from every key to every other, also with loops that stop early.
template<class S, class C>
void ranges() {
    using K = typename S::key_type;
    const C comp;
    S s;
    std::set<K, C> m;
    for (int n = 0; n <= 20; ++n) {
        for (int a = 0; a <= n + 2; ++a) for (int b = 0; b <= n + 2; ++b) {
            const K lo = key<K>(a), hi = key<K>(b);
            std::vector<K> model, all, some;
            if (comp(lo, hi)) model.assign(m.lower_bound(lo), m.lower_bound(hi));
            s.for_each(lo, hi, [&](const K& k) { all.push_back(k); });
            CHECK(all == model);
            s.for_each(lo, hi, [&](const K& k) { some.push_back(k); return some.size() < 2; });
            model.resize(std::min<std::size_t>(model.size(), 2), lo);
            CHECK(some == model);
        }
        s.insert(key<K>(n));
        m.insert(key<K>(n));
    }
}

// Counting in a hundred maps at a time, so that empty ones and ones of every small size take turns.
template<class Map, class K, class C>
void counters() {
    std::mt19937 rng(3);
    for (int kinds : {1, 2, 3, 9}) {
        std::vector<Map> a(100);
        std::vector<std::map<K, int, C>> m(100);
        for (int step = 0; step < 6000; ++step) {
            const std::size_t i = rng() % a.size();
            const K k = key<K>(static_cast<int>(rng() % static_cast<unsigned>(kinds)));
            if (rng() % 4 == 0) CHECK(a[i].erase(k) == m[i].erase(k));
            else if (rng() % 64 == 0) a[i] = Map(), m[i].clear();
            else if (rng() % 2) CHECK(++a[i][k] == ++m[i][k]);
            else CHECK(++a[i][K(k)] == ++m[i][k]);
            CHECK(a[i].size() == m[i].size() && a[i].contains(k) == m[i].contains(k));
            check_tree(a[i]);
            if (m[i].contains(k)) CHECK(a[i].at(k) == m[i].at(k) && a[i].find(k)->second == m[i].at(k));
            else CHECK(a[i].find(k) == a[i].end());
        }
        for (std::size_t i = 0; i < a.size(); ++i) {
            const Map copy(a[i]); // Many of them had more elements before.
            check_tree(copy);
            CHECK(copy == a[i] && copy.size() == m[i].size());
            auto at = m[i].begin();
            for (auto it = copy.begin(); it != copy.end(); ++it, ++at) CHECK(at != m[i].end() && it->first == at->first && it->second == at->second);
            CHECK(at == m[i].end());
        }
    }
}

// Every small container assigned to every other, which may have memory that fits.
template<class C, class K>
void assignments() {
    std::vector<int> all(22);
    for (int n = 0; n < 22; ++n) all[static_cast<std::size_t>(n)] = n;
    for (int n : {31, 32, 33, 48, 49, 70}) all.push_back(n);
    const auto add = [](C& c, int i) {
        if constexpr (requires { typename C::mapped_type; }) c.try_emplace(key<K>(i), i);
        else c.insert(key<K>(i));
    };
    const auto filled = [&](int first, int n) {
        C c;
        for (int i = 0; i < n; ++i) add(c, first + (i % 2 ? n - 1 - i / 2 : i / 2)); // From both ends.
        return c;
    };
    for (int n : all) for (int m : all) {
        const C from = filled(100, n);
        C to = filled(0, m);
        if (m % 3 == 1) for (int i = 1; i < m; ++i) to.erase(key<K>(i)); // Its memory is for more.
        to = from;
        check_tree(to);
        CHECK(to == from && to.size() == static_cast<std::size_t>(n) && !to.contains(key<K>(0)));
        C& same = to;
        to = same;
        check_tree(to);
        CHECK(to == from);
        for (int i = 0; i < 5; ++i) add(to, i);
        check_tree(to);
        CHECK(to.size() == static_cast<std::size_t>(n) + 5);
        for (int i = 0; i < n; ++i) CHECK(to.erase(key<K>(100 + i)) == 1);
        check_tree(to);
        CHECK(to == filled(0, 5) && from == filled(100, n));
    }
}

// A map as a member of its own value type, which is incomplete when the map's class is made.
struct branch {
    vibes::map<char, branch> next;
    int words = 0;
};
void branches() {
    branch a;
    a.next['x'].next['y'].words = 3;
    branch b = a;
    CHECK(b.next.size() == 1 && b.next['x'].next.size() == 1 && b.next['x'].next['y'].words == 3);
}

// Keep the first key and erase through leaf boundaries until the root collapses.
template<class Set>
void erase_across_leaves() {
    Set s;
    constexpr int n = 2048;
    for (int i = 0; i < n; ++i) s.insert(i);
    auto it = std::next(s.begin());
    for (int i = 1; i < n;) {
        const int count = std::min(n - i, 1 + i % 37);
        it = s.erase(it, std::next(it, count));
        i += count;
        CHECK(s.size() == static_cast<std::size_t>(n - i + 1));
        CHECK(*s.begin() == 0 && it == std::next(s.begin()));
        CHECK(i == n ? it == s.end() : it != s.end() && *it == i);
        check_tree(s);
    }
}

// Equal keys, in the order in which they came.
template<class K, class C = std::less<K>>
void equal_keys() {
    using value = std::pair<const K, int>;
    std::mt19937 rng(5);
    for (int kinds : {1, 3, 20}) for (int most : {6, 20, 49, 70}) {
        vibes::multimap<K, int, C> s;
        std::multimap<K, int, C> m;
        const auto same = [&] {
            CHECK(s.size() == m.size() && std::equal(s.begin(), s.end(), m.begin(), m.end(), [](const value& a, const value& b) { return a.first == b.first && a.second == b.second; }));
            check_tree(s);
        };
        for (int step = 0; step < 4000; ++step) {
            const K k = key<K>(static_cast<int>(rng() % static_cast<unsigned>(kinds)));
            const auto at = static_cast<std::ptrdiff_t>(rng() % (m.size() + 1));
            if (static_cast<int>(m.size()) >= most || rng() % 8 == 0) CHECK(s.erase(k) == m.erase(k));
            else if (rng() % 2) s.emplace(k, step), m.emplace(k, step);
            else s.emplace_hint(std::next(s.cbegin(), at), k, step), m.emplace_hint(std::next(m.cbegin(), at), k, step);
            if (!m.empty() && rng() % 4 == 0) {
                const auto one = static_cast<std::ptrdiff_t>(rng() % m.size());
                const auto a = s.erase(std::next(s.cbegin(), one));
                const auto b = m.erase(std::next(m.cbegin(), one));
                CHECK((a == s.end()) == (b == m.end()) && (b == m.end() || a->second == b->second));
            }
            same();
            CHECK(s.count(k) == m.count(k) && s.contains(k) == (m.count(k) != 0) && (s.find(k) == s.end()) == (m.count(k) == 0));
            const auto [lo, hi] = s.equal_range(k);
            const auto [mlo, mhi] = m.equal_range(k);
            CHECK(std::distance(s.begin(), lo) == std::distance(m.begin(), mlo) && std::distance(lo, hi) == std::distance(mlo, mhi));
            CHECK(s.lower_bound(k) == lo && s.upper_bound(k) == hi);
            if (lo != hi) CHECK(s.find(k) == lo); // The first of them, as the wiki promises.
        }
    }
}

template<class K, class C = std::less<K>>
void all_kinds() {
    counts<vibes::set<K, C>>();
    counts<vibes::fastset<K, C>>();
    counts<vibes::fastfastset<K, C>>();
    equal_keys<K, C>();
    ranges<vibes::fastset<K, C>, C>();
    ranges<vibes::fastfastset<K, C>, C>();
    ranges<vibes::fastwriteset<K, C>, C>();
    counters<vibes::map<K, int, C>, K, C>();
    counters<vibes::fastmap<K, int, C>, K, C>();
    sizes<vibes::set<K, C>, K, C>();
    sizes<vibes::fastset<K, C>, K, C>();
    sizes<vibes::fastfastset<K, C>, K, C>();
    sizes<vibes::fastwriteset<K, C>, K, C>();
    stable<K, C>();
    assignments<vibes::set<K, C>, K>();
    assignments<vibes::map<K, int, C>, K>();
    assignments<vibes::fastset<K, C>, K>();
    assignments<vibes::fastmap<K, int, C>, K>();
    assignments<vibes::fastfastset<K, C>, K>();
}

// Memory runs out at each allocation of a copy in turn. What was assigned to stays usable.
template<class C>
void copies_without_memory() {
    using K = typename C::key_type;
    const auto k = [](int i) {
        if constexpr (std::is_same_v<K, std::string>) return "a text that needs memory of its own " + std::to_string(100 + i);
        else return i;
    };
    const auto add = [&](C& c, int i) {
        if constexpr (requires { typename C::mapped_type; }) c.try_emplace(k(i), std::string(40, 'v'));
        else c.insert(k(i));
    };
    for (int had : {1, 2, 5}) for (int n : {1, 2, 3, 4, 7, 8, 16, 20, 31, 48, 60}) {
        C from;
        for (int i = 0; i < n; ++i) add(from, i);
        bool complete = false;
        for (long allowed = 0; !complete; ++allowed) {
            C to;
            for (int i = 0; i < had; ++i) add(to, 500 + i);
            allowed_news = allowed;
            try {
                to = from;
                complete = true;
            } catch (const std::bad_alloc&) {}
            allowed_news = -1;
            check_tree(to);
            CHECK(complete ? to == from : to.size() <= from.size());
            for (int i = 0; i < static_cast<int>(to.size()); ++i) CHECK(to.contains(k(i)));
            add(to, 600);
            check_tree(to);
            CHECK(to.contains(k(600)));
            allowed_news = allowed;
            try {
                const C copy(from);
                allowed_news = -1;
                CHECK(complete && copy == from);
            } catch (const std::bad_alloc&) {}
            allowed_news = -1;
        }
    }
}

} // namespace

int main() {
    branches();
    if (in_part(0)) {
        erase_across_leaves<vibes::set<int>>();
        erase_across_leaves<vibes::fastset<int>>();
        all_kinds<int>();
        all_kinds<std::uint64_t, std::greater<std::uint64_t>>();
        all_kinds<short>();
    }
    if (in_part(1)) {
        all_kinds<std::string>();
        all_kinds<double>();
        all_kinds<pair_key, by_b_then_a>();
    }
    if (in_part(2)) {
        all_kinds<large_key>();
        all_kinds<wide>();
        lazy();
        maps<vibes::map<std::string, std::unique_ptr<int>>>();
        maps<vibes::fastmap<std::string, std::unique_ptr<int>>>();
        maps<vibes::fastfastmap<std::string, std::unique_ptr<int>>>();
    }
    if (in_part(3)) {
        refused<vibes::set<int, std::less<int>, counting<int>>>();
        refused<vibes::fastset<int, std::less<int>, counting<int>>>();
        refused<vibes::fastfastset<int, std::less<int>, counting<int>>>();
        refused<vibes::set<std::string, std::less<std::string>, counting<std::string>>>();
        refused<vibes::fastfastset<std::string, std::less<std::string>, counting<std::string>>>();
        refused<vibes::set<wide, std::less<wide>, counting<wide>>>();
        refused<vibes::fastset<wide, std::less<wide>, counting<wide>>>();
        copies_without_memory<vibes::set<std::string>>();
        copies_without_memory<vibes::map<std::string, std::string>>();
        copies_without_memory<vibes::map<int, std::string>>();
        copies_without_memory<vibes::fastset<std::string>>();
        copies_without_memory<vibes::fastmap<int, std::string>>();
        throwing<vibes::set<moody>>();
        throwing<vibes::fastfastset<moody>>();
    }
}
