// unordered_multiset and unordered_multimap. A plain vector says what order the elements must
// have: a new one goes in front of those with its key, or to the end if it is the first, and
// everything else leaves the order alone. Also local iterators of all four tables.
#include <vibes/unordered.hpp>

#include "../faults.hpp"

#include <algorithm>
#include <bit>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory>
#include <memory_resource>
#include <numeric>
#include <random>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifndef VIBES_TEST_PART
constexpr bool in_part(int) { return true; }
#else
constexpr bool in_part(int part) { return part == VIBES_TEST_PART; }
#endif

#define CHECK(x) ((x) ? void() : fail(__LINE__, #x))

namespace {

[[noreturn]] void fail(int line, const char* what) {
    std::printf("line %d: %s\n", line, what);
    std::exit(1);
}

struct own {
    std::uint32_t v;
    friend bool operator==(const own&, const own&) = default;
};
struct heavy { // Code of the user's runs whenever one is made.
    std::unique_ptr<int> p;
    heavy(int v) : p(new int(v)) {}
    heavy(const heavy& o) : p(new int(*o.p)) {}
    friend bool operator==(const heavy& a, const heavy& b) { return *a.p == *b.p; }
};
struct alignas(64) wide {
    int v;
    friend bool operator==(const wide&, const wide&) = default;
};

std::size_t number(std::uint32_t v) { return v; }
std::size_t number(std::uint64_t v) { return v; }
std::size_t number(short v) { return static_cast<std::size_t>(v); }
std::size_t number(const own& v) { return v.v; }
std::size_t number(const heavy& v) { return static_cast<std::size_t>(*v.p); }
std::size_t number(const wide& v) { return static_cast<std::size_t>(v.v); }
std::size_t number(const std::string& v) { return std::hash<std::string>()(v); }

struct quick {
    template<class K> std::size_t operator()(const K& k) const noexcept { return number(k) * 0x9e3779b97f4a7c15u; }
};
struct slow { // Can throw, as far as the table knows, and has many collisions.
    template<class K> std::size_t operator()(const K& k) const { return number(k) % 13; }
};
struct turned { // With a state, which local iterators need too.
    int by = 5;
    std::size_t operator()(std::uint32_t k) const noexcept { return std::rotl(k * 0x9e3779b97f4a7c15u, by); }
};
struct same_for_all {
    template<class K> std::size_t operator()(const K&) const noexcept { return 5; }
};

template<class K>
K make(int i) {
    if constexpr (std::is_same_v<K, std::string>) return "key " + std::to_string(i) + (i % 3 ? "" : " with a tail that needs the heap");
    else if constexpr (std::is_same_v<K, own>) return own{static_cast<std::uint32_t>(i)};
    else return K(static_cast<std::conditional_t<std::is_integral_v<K>, K, int>>(i));
}

// Each element has a number of its own. Two types of it, because the tables of an element type
// allocate differently once a program uses node handles with it.
struct tag { int id; friend bool operator==(const tag&, const tag&) = default; };
struct node_tag { int id; friend bool operator==(const node_tag&, const node_tag&) = default; };

template<class K, class Hash, class Tag, class Equal = std::equal_to<K>>
class twins {
    static constexpr bool with_nodes = std::is_same_v<Tag, node_tag>;
    using table = vibes::unordered_multimap<K, Tag, Hash, Equal>;
    using entry = std::pair<int, int>; // Key and number.
    using reference = std::vector<entry>;

    std::mt19937 rng;
    int keys, last = 0;
    table t, other;
    reference r, other_r;
    std::map<int, const void*> places; // Of the elements of t.

    int pick(int n) { return std::uniform_int_distribution<int>(0, n - 1)(rng); }
    static typename reference::iterator first_of(reference& r, int key) {
        return std::find_if(r.begin(), r.end(), [&](const entry& e) { return e.first == key; });
    }
    static typename reference::iterator end_of(reference& r, int key) {
        return std::find_if(first_of(r, key), r.end(), [&](const entry& e) { return e.first != key; });
    }
    static void add(reference& r, entry e) { r.insert(first_of(r, e.first), e); }
    auto at(std::size_t i) { return std::next(t.begin(), static_cast<std::ptrdiff_t>(i)); }
    void moved() { // All elements may have other addresses now.
        places.clear();
        for (auto& e : t) places[e.second.id] = &e;
    }

public:
    twins(unsigned seed, int keys) : rng(seed), keys(keys) {}

    void check(const table& t, reference& r) {
        CHECK(t.size() == r.size() && t.empty() == r.empty());
        auto i = r.begin();
        for (const auto& [k, v] : t) {
            CHECK(i != r.end() && k == make<K>(i->first) && v.id == i->second);
            ++i;
        }
        CHECK(i == r.end());
        CHECK(t.load_factor() <= t.max_load_factor());
    }
    void check_places() {
        for (auto& e : t) {
            const auto [i, fresh] = places.try_emplace(e.second.id, &e);
            CHECK(fresh || i->second == &e);
        }
    }
    void check_lookups() {
        const table& c = t;
        for (int k = 0; k < keys + 2; ++k) {
            const K key = make<K>(k);
            const auto from = first_of(r, k), to = end_of(r, k);
            const auto n = static_cast<std::size_t>(to - from);
            CHECK(t.count(key) == n && t.contains(key) == (n > 0));
            const auto [a, b] = c.equal_range(key);
            CHECK(static_cast<std::size_t>(std::distance(a, b)) == n);
            CHECK(c.find(key) == (n ? a : c.end()));
            if (n) CHECK(a->second.id == from->second);
            if (n) CHECK(b == c.end() ? to == r.end() : b->second.id == to->second);
        }
    }
    void check_buckets() {
        std::set<int> seen;
        std::size_t all = 0;
        for (std::size_t b = 0; b < t.bucket_count(); ++b) {
            std::size_t n = 0;
            const K* before = nullptr;
            std::set<const void*> keys_seen;
            for (auto i = t.begin(b); i != t.end(b); ++i, ++n) {
                CHECK(t.bucket(i->first) == b && seen.insert(i->second.id).second);
                if (!before || !(*before == i->first)) CHECK(keys_seen.insert(&*t.find(i->first)).second); // Equal ones side by side.
                before = &i->first;
            }
            CHECK(n == t.bucket_size(b));
            all += n;
        }
        CHECK(all == t.size());
    }

    void step() {
        const int k = pick(keys);
        switch (pick(with_nodes ? 26 : 20)) {
        case 0: case 1: case 2: case 3: case 4: {
            const auto i = t.emplace(make<K>(k), Tag{++last});
            CHECK(i->second.id == last && i->first == make<K>(k));
            add(r, {k, last});
            break;
        }
        case 5: {
            const typename table::value_type v(make<K>(k), Tag{++last});
            CHECK(t.insert(v)->second.id == last);
            add(r, {k, last});
            break;
        }
        case 6: { // With a hint, which counts if it has the same key.
            const std::size_t i = static_cast<std::size_t>(pick(static_cast<int>(r.size()) + 1));
            const typename table::const_iterator hint = at(i);
            t.emplace_hint(hint, make<K>(k), Tag{++last});
            if (i < r.size() && r[i].first == k) r.insert(r.begin() + static_cast<std::ptrdiff_t>(i) + 1, {k, last});
            else add(r, {k, last});
            break;
        }
        case 7: {
            std::vector<typename table::value_type> more;
            for (int n = pick(20); n; --n) {
                const int key = pick(keys);
                more.emplace_back(make<K>(key), Tag{++last});
                add(r, {key, last});
            }
            t.insert(more.begin(), more.end());
            break;
        }
        case 8: case 9: case 10: case 11: {
            if (r.empty()) break;
            const int i = pick(static_cast<int>(r.size()));
            places.erase(r[static_cast<std::size_t>(i)].second);
            const auto after = t.erase(at(static_cast<std::size_t>(i)));
            r.erase(r.begin() + i);
            CHECK(after == at(static_cast<std::size_t>(i)));
            break;
        }
        case 12: case 13: {
            const auto from = first_of(r, k), to = end_of(r, k);
            for (auto i = from; i != to; ++i) places.erase(i->second);
            CHECK(t.erase(make<K>(k)) == static_cast<std::size_t>(to - from));
            r.erase(from, to);
            break;
        }
        case 14: {
            const int from = pick(static_cast<int>(r.size()) + 1), to = from + pick(static_cast<int>(r.size()) - from + 1);
            if (pick(4)) break;
            for (int i = from; i != to; ++i) places.erase(r[static_cast<std::size_t>(i)].second);
            const auto after = t.erase(at(static_cast<std::size_t>(from)), at(static_cast<std::size_t>(to)));
            CHECK(after == at(static_cast<std::size_t>(from)));
            r.erase(r.begin() + from, r.begin() + to);
            break;
        }
        case 15: {
            other = t;
            other_r = r;
            CHECK(other == t);
            break;
        }
        case 16: {
            t.swap(other);
            std::swap(r, other_r);
            moved();
            break;
        }
        case 17: {
            table x(std::move(t));
            CHECK(t.empty() && t.begin() == t.end());
            if (pick(2)) t = std::move(x);
            else t.swap(x);
            break;
        }
        case 18:
            if (pick(2)) t.rehash(static_cast<std::size_t>(pick(3) ? 0 : pick(500)));
            else t.reserve(static_cast<std::size_t>(pick(400)));
            break;
        case 19:
            if (pick(12) == 0) {
                t.clear();
                r.clear();
                places.clear();
            } else {
                const int odd = pick(7);
                const auto gone = [&](int id) { return id % 7 == odd; };
                for (const entry& e : r) if (gone(e.second)) places.erase(e.second);
                const auto n = erase_if(t, [&](const auto& e) { return gone(e.second.id); });
                CHECK(n == static_cast<std::size_t>(std::erase_if(r, [&](const entry& e) { return gone(e.second); })));
            }
            break;
        default:
            if constexpr (with_nodes) step_with_nodes(k);
        }
    }
    void step_with_nodes(int k) {
        switch (pick(4)) {
        case 0: { // Out and in again, maybe with another key.
            if (r.empty()) return;
            const int i = pick(static_cast<int>(r.size()));
            auto node = t.extract(at(static_cast<std::size_t>(i)));
            entry e = r[static_cast<std::size_t>(i)];
            r.erase(r.begin() + i);
            CHECK(node && node.mapped().id == e.second && node.key() == make<K>(e.first));
            if constexpr (std::is_move_assignable_v<K>) if (pick(2)) {
                node.key() = make<K>(k);
                e.first = k;
            }
            const std::size_t h = static_cast<std::size_t>(pick(static_cast<int>(r.size()) + 1));
            if (pick(2) && h < r.size()) {
                CHECK(t.insert(at(h), std::move(node))->second.id == e.second);
                if (r[h].first == e.first) r.insert(r.begin() + static_cast<std::ptrdiff_t>(h) + 1, e);
                else add(r, e);
            } else {
                CHECK(t.insert(std::move(node))->second.id == e.second);
                add(r, e);
            }
            CHECK(node.empty());
            break;
        }
        case 1: {
            auto node = t.extract(make<K>(k));
            const auto i = first_of(r, k);
            CHECK(node.empty() == (i == r.end()));
            if (!node) return;
            CHECK(node.mapped().id == i->second);
            places.erase(i->second);
            r.erase(i);
            break;
        }
        case 2: { // From a table with another hash function.
            vibes::unordered_multimap<K, Tag, slow> more;
            reference more_r;
            for (int n = pick(30); n; --n) {
                const int key = pick(keys);
                more.emplace(make<K>(key), Tag{++last});
                add(more_r, {key, last});
            }
            t.merge(more);
            CHECK(more.empty());
            for (const entry& e : more_r) add(r, e);
            break;
        }
        case 3: { // To a table without equal keys and back. That one keeps the first of each.
            vibes::unordered_map<K, Tag, slow> one;
            one.merge(t);
            std::set<int> there;
            reference kept, left;
            for (const entry& e : r) (there.insert(e.first).second ? kept : left).push_back(e);
            check(t, left);
            CHECK(one.size() == kept.size());
            t.merge(one);
            CHECK(one.empty());
            for (const entry& e : kept) add(left, e);
            r = left;
            // The order in the other table is up to that.
            std::vector<int> now;
            for (const auto& e : t) now.push_back(e.second.id);
            std::map<int, int> key_of;
            for (const entry& e : r) key_of[e.second] = e.first;
            CHECK(now.size() == r.size());
            r.clear();
            for (int id : now) r.emplace_back(key_of.at(id), id);
            break;
        }
        }
    }
    void run(int steps) {
        for (int i = 0; i < steps; ++i) {
            step();
            check(t, r);
            check_places();
            if (i % 8 == 0) check_lookups();
            if (i % 32 == 0) check_buckets();
        }
        check(other, other_r);
        CHECK((t == other) == same(r, other_r));
        check_shuffled();
    }
    static bool same(reference a, reference b) {
        std::sort(a.begin(), a.end());
        std::sort(b.begin(), b.end());
        return a == b;
    }
    // Equal tables with another order, and one that differs in one element.
    void check_shuffled() {
        std::vector<entry> order(r.begin(), r.end());
        std::shuffle(order.begin(), order.end(), rng);
        table u;
        for (const entry& e : order) u.emplace(make<K>(e.first), Tag{e.second});
        CHECK(u == t && t == u);
        if (r.empty()) return;
        u.begin()->second.id = -1;
        CHECK(!(u == t));
        u.erase(u.begin());
        CHECK(u != t);
    }
};

template<class K, class Hash, class Equal = std::equal_to<K>>
void random_changes() {
    for (unsigned seed = 1; seed <= 6; ++seed)
        for (int keys : {1, 4, 40, 700}) {
            twins<K, Hash, tag, Equal>(seed, keys).run(400);
            twins<K, Hash, node_tag, Equal>(seed, keys).run(400);
        }
}

// ------------------------------------------------------------ comparing

// Tables with few different elements, so that many differ only in the order, in how many of a key
// they have or in one value. Sorted elements say whether two of them are equal.
template<class K, class Hash>
void compare() {
    std::mt19937 rng(7);
    int equal = 0, different = 0;
    for (int n : {1, 2, 3, 4, 5, 6, 9, 20, 150}) for (int round = 0; round < 400; ++round) {
        const int keys = 1 + static_cast<int>(rng() % static_cast<unsigned>(n)), values = 1 + round % 3;
        std::vector<std::pair<int, int>> a, b;
        for (int i = 0; i < n; ++i) a.emplace_back(rng() % static_cast<unsigned>(keys), rng() % static_cast<unsigned>(values));
        b = a;
        if (round % 4) std::shuffle(b.begin(), b.end(), rng);
        if (round % 2) {
            auto& change = b[rng() % b.size()];
            (round % 8 < 4 ? change.first : change.second) = static_cast<int>(rng() % 3);
        }
        vibes::unordered_multimap<K, int, Hash> x, y;
        vibes::unordered_multiset<K, Hash> p, q;
        for (auto [k, v] : a) x.emplace(make<K>(k), v), p.insert(make<K>(k));
        for (auto [k, v] : b) y.emplace(make<K>(k), v), q.insert(make<K>(k));
        const auto only_keys = [](std::vector<std::pair<int, int>> r) {
            for (auto& e : r) e.second = 0;
            return r;
        };
        const auto same = [](auto r, auto s) {
            std::sort(r.begin(), r.end());
            std::sort(s.begin(), s.end());
            return r == s;
        };
        CHECK((x == y) == same(a, b) && (y == x) == same(a, b));
        CHECK((p == q) == same(only_keys(a), only_keys(b)) && (q == p) == same(only_keys(a), only_keys(b)));
        ++(x == y ? equal : different);
        y.clear();
        CHECK(x != y && y != x);
    }
    CHECK(equal > 500 && different > 500);
}
// New tables of all sizes, with few and with many elements of a key, and full groups.
template<class K, class Hash>
void rehash(int most) {
    for (int n = 1; n <= most; n = n * 3 / 2 + 1) for (int copies : {1, 3, 40}) {
        vibes::unordered_multiset<K, Hash> t;
        for (int i = 0; i < n; ++i) t.insert(make<K>(i / copies));
        const std::vector<K> order(t.begin(), t.end());
        for (std::size_t cells : {0, n / 2, n, 2 * n, 5 * n, 0}) {
            t.rehash(static_cast<std::size_t>(cells));
            CHECK(t.size() == order.size() && std::equal(t.begin(), t.end(), order.begin()));
            for (int k = 0; k * copies < n; ++k) CHECK(t.count(make<K>(k)) == static_cast<std::size_t>(std::min(copies, n - k * copies)));
            CHECK(!t.contains(make<K>(n)));
        }
    }
}

// Every place in a group: take a key out, put it back, and add a second one beside it. The search for
// its equal must find it wherever it is, and must not find the one that was just erased.
template<class K, class Hash>
void replace_one_by_one() {
    for (int n = 1; n <= 70; ++n) {
        vibes::unordered_multiset<K, Hash> t;
        for (int i = 0; i < n; ++i) t.insert(make<K>(i));
        for (int i = 0; i < n; ++i) {
            const K k = make<K>(i);
            t.erase(t.find(k));
            CHECK(!t.contains(k));
            t.insert(k);
            CHECK(t.count(k) == 1);
            t.insert(k);
            CHECK(t.count(k) == 2);
            t.erase(t.find(k));
            CHECK(t.count(k) == 1 && t.size() == static_cast<std::size_t>(n));
        }
        for (int i = 0; i < n; ++i) CHECK(t.count(make<K>(i)) == 1);
    }
}

// ------------------------------------------------------- local iterators

template<class T>
typename T::value_type element(int i) {
    if constexpr (requires { typename T::mapped_type; }) return {make<typename T::key_type>(i), i};
    else return make<typename T::key_type>(i);
}
template<class T>
const auto& key_of(const typename T::value_type& v) {
    if constexpr (requires { typename T::mapped_type; }) return v.first;
    else return v;
}

// Local iterators go on with their elements in another table, after any number of moves.
template<class T>
void follow() {
    std::mt19937 rng(3);
    for (int n : {1, 3, 5, 60, 400}) {
        T a, b;
        for (int i = 0; i < n; ++i) a.insert(element<T>(i % 60));
        b.insert(element<T>(1000));
        const std::size_t count = a.bucket_count();
        for (std::size_t bucket = 0; bucket < count; ++bucket) {
            std::vector<const void*> want, got;
            for (auto i = a.begin(bucket); i != a.end(bucket); ++i) want.push_back(&*i);
            auto x = a.begin(bucket);
            const auto y = a.cbegin(bucket);
            typename T::const_local_iterator z;
            z = x;
            for (; x != a.end(bucket); ++x) {
                got.push_back(&*x);
                switch (rng() % 4) {
                case 0: a.swap(b); break;
                case 1: {
                    T c(std::move(a));
                    a = std::move(c);
                    break;
                }
                case 2: b = std::move(a); swap(a, b); break;
                }
                if (b.size() > a.size()) a.swap(b);
            }
            if (b.size() > a.size()) a.swap(b);
            if (b.empty()) b.insert(element<T>(1000));
            CHECK(want == got);
            CHECK(static_cast<std::size_t>(std::distance(y, a.cend(bucket))) == want.size());
            CHECK(static_cast<std::size_t>(std::distance(z, a.cend(bucket))) == want.size());
        }
    }
}
// While a bucket is walked, elements come and go. Those that stay are seen once.
template<class T>
void change_while_walking() {
    std::mt19937 rng(4);
    for (int round = 0; round < 300; ++round) {
        T t;
        for (int i = 0; i < 100; ++i) t.insert(element<T>(static_cast<int>(rng() % 60)));
        const std::size_t bucket = rng() % t.bucket_count();
        std::set<const void*> stay, seen;
        for (auto i = t.begin(bucket); i != t.end(bucket); ++i) stay.insert(&*i);
        for (auto i = t.begin(bucket); i != t.end(bucket); ++i) {
            CHECK(seen.insert(&*i).second);
            for (int n = 3; n; --n) t.insert(element<T>(static_cast<int>(rng() % 1000)));
            const auto gone = std::next(t.begin(), static_cast<std::ptrdiff_t>(rng() % t.size()));
            if (&*gone == &*i) continue;
            stay.erase(&*gone);
            seen.erase(&*gone); // A new element can take its place.
            t.erase(gone);
        }
        CHECK(std::includes(seen.begin(), seen.end(), stay.begin(), stay.end()));
    }
}
// Many threads walk through one table, and move tables of their own meanwhile.
void walk_on_many_threads() {
    using table = vibes::unordered_multiset<std::uint32_t>;
    table t;
    for (std::uint32_t i = 0; i < 3000; ++i) t.insert(i % 1000);
    std::vector<std::thread> threads;
    std::vector<std::size_t> sums(12);
    for (std::size_t n = 0; n < sums.size(); ++n) threads.emplace_back([&, n] {
        table mine(t), spare;
        for (std::size_t b = n; b < t.bucket_count(); b += sums.size())
            for (auto i = t.begin(b), j = mine.begin(b); i != t.end(b); ++i, ++j) {
                spare = std::move(mine);
                mine.swap(spare);
                CHECK(*i == *j);
                sums[n] += *i;
            }
    });
    for (std::thread& x : threads) x.join();
    CHECK(std::accumulate(sums.begin(), sums.end(), std::size_t{0}) == 3 * 499500);
}

// ------------------------------------------------- elements that use their table

struct busy_key;
struct busy_hash { std::size_t operator()(const busy_key& k) const noexcept; };
using busy_table = vibes::unordered_multiset<busy_key, busy_hash>;
struct busy_key {
    int v;
    busy_table* in = nullptr;
    int make = 0, unmake = 0; // How many elements it adds when it is made, or takes away when it is destroyed.
    busy_key(int v) : v(v) {}
    busy_key(int v, busy_table* in, int make, int unmake) : v(v), in(in), make(make), unmake(unmake) { add(); }
    busy_key(const busy_key& o) : v(o.v) {}
    ~busy_key() {
        for (; unmake; --unmake) if (!in->empty()) in->erase(in->begin());
    }
    void add() const { for (int i = 0; i < make; ++i) in->emplace(v + i % 2); }
    friend bool operator==(const busy_key& a, const busy_key& b) { return a.v == b.v; }
};
std::size_t busy_hash::operator()(const busy_key& k) const noexcept { return static_cast<std::size_t>(k.v); }

void nested() {
    for (int before : {0, 1, 3, 4, 14, 15, 100}) for (int more : {1, 2, 5, 200}) {
        busy_table t;
        for (int i = 0; i < before; ++i) t.emplace(i % 5);
        const auto i = t.emplace(3, &t, more, 0);
        CHECK(i->v == 3 && t.size() == static_cast<std::size_t>(before + more + 1));
        std::map<int, int> n;
        for (const auto& k : t) ++n[k.v];
        for (auto [k, c] : n) CHECK(t.count(k) == static_cast<std::size_t>(c));
        // This one takes others along, from the same key and from others.
        const auto last = t.emplace(3, &t, 0, more);
        const std::size_t size = t.size();
        t.erase(last);
        CHECK(t.size() == size - 1 - std::min(size - 1, static_cast<std::size_t>(more)));
        CHECK(static_cast<std::size_t>(std::distance(t.begin(), t.end())) == t.size());
        t.emplace(3, &t, more, 0);
        struct emptier { busy_table& t; emptier(busy_table& t) : t(t) { t.clear(); } operator int() const { return 9; } };
        t.emplace(emptier(t));
        CHECK(t.size() == 1 && t.count(9) == 1);
    }
}

// ------------------------------------------------------------- failures

// Running out of memory or an exception from the caller's functions must lose no memory and
// leave the table in order.
#if defined(__cpp_exceptions)
int calls_left = -1; // Until one of the caller's functions throws, or -1 for never.
void maybe_throw() {
    if (calls_left >= 0 && calls_left-- == 0) throw 1;
}
struct risky {
    int v;
    static inline int alive = 0;
    risky(int v) : v(v) { maybe_throw(); ++alive; }
    risky(const risky& o) : v(o.v) { maybe_throw(); ++alive; }
    ~risky() { --alive; }
    friend bool operator==(const risky& a, const risky& b) { maybe_throw(); return a.v == b.v; }
};
struct risky_hash {
    std::size_t operator()(const risky& r) const { maybe_throw(); return static_cast<std::size_t>(r.v) * 0x9e3779b97f4a7c15u; }
};
using risky_table = vibes::unordered_multiset<risky, risky_hash, std::equal_to<>, faults::allocator<risky>>;

void check_order(const risky_table& t) {
    std::map<int, std::size_t> n;
    std::size_t all = 0;
    int before = -1;
    for (const risky& r : t) {
        if (r.v != before) CHECK(!n.contains(r.v)); // Equal ones side by side.
        before = r.v;
        ++n[r.v];
        ++all;
    }
    CHECK(all == t.size());
    for (auto [v, c] : n) CHECK(t.count(risky(v)) == c);
}
template<class F>
void fail_at_every_step(int size, bool all_or_nothing, F change) {
    for (int* fuse : {&calls_left, &faults::left}) {
        for (int step = 0;; ++step) {
            bool finished = true;
            {
                risky_table a, b;
                for (int i = 0; i < size; ++i) {
                    a.emplace(i % (size / 3 + 1));
                    b.emplace(i % 7 + size / 2);
                }
                const std::size_t before = a.size();
                *fuse = step;
                try { change(a, b); } catch (...) { finished = false; }
                *fuse = -1;
                check_order(a);
                check_order(b);
                CHECK(finished || !all_or_nothing || a.size() == before);
                a.emplace(1); // Still works.
                check_order(a);
            }
            CHECK(faults::live[0] == 0 && risky::alive == 0);
            if (finished) break;
        }
    }
}
void failures() {
    for (const int size : {0, 1, 4, 5, 14, 15, 60}) {
        fail_at_every_step(size, true, [](risky_table& a, risky_table&) { a.emplace(2); });
        fail_at_every_step(size, true, [](risky_table& a, risky_table&) { a.emplace(1000); });
        fail_at_every_step(size, true, [](risky_table& a, risky_table&) { a.emplace_hint(a.begin(), 0); });
        fail_at_every_step(size, false, [](risky_table& a, risky_table& b) { a.insert(b.begin(), b.end()); });
        fail_at_every_step(size, true, [](risky_table& a, risky_table&) { risky_table c(a); CHECK(c.size() == a.size()); });
        fail_at_every_step(size, false, [](risky_table& a, risky_table& b) { a = b; });
        fail_at_every_step(size, true, [](risky_table& a, risky_table&) { a.rehash(300); });
        fail_at_every_step(size, false, [](risky_table& a, risky_table&) { a.erase(risky(0)); });
        fail_at_every_step(size, true, [](risky_table& a, risky_table& b) { (void)(a == b); });
    }
}
// The same with elements that stand alone in memory, because the program uses node handles.
struct risky_node : risky { using risky::risky; };
struct risky_node_hash { std::size_t operator()(const risky_node& r) const { return risky_hash()(r); } };
struct risky_node_hash_2 { std::size_t operator()(const risky_node& r) const { maybe_throw(); return static_cast<std::size_t>(r.v) % 5; } };
template<class From>
void failing_merges() {
    using to = vibes::unordered_multiset<risky_node, risky_node_hash, std::equal_to<>, faults::allocator<risky_node>>;
    for (const int size : {1, 5, 40})
        for (int* fuse : {&calls_left, &faults::left})
            for (int step = 0;; ++step) {
                bool finished = true;
                {
                    to a;
                    From b;
                    for (int i = 0; i < size; ++i) {
                        a.emplace(i % 9);
                        b.emplace(i / 2);
                    }
                    const std::size_t all = a.size() + b.size();
                    typename to::node_type node;
                    *fuse = step;
                    try {
                        a.merge(b);
                        node = a.extract(a.begin());
                        a.insert(std::move(node));
                        b.merge(a);
                    } catch (...) { finished = false; }
                    *fuse = -1;
                    CHECK(a.size() + b.size() + !node.empty() == all);
                    std::size_t n = 0;
                    for (const auto& r : a) CHECK(a.contains(r)), ++n;
                    for (const auto& r : b) CHECK(b.contains(r)), ++n;
                    CHECK(n == a.size() + b.size());
                }
                CHECK(faults::live[0] == 0 && risky::alive == 0);
                if (finished) break;
            }
}
#endif

// ------------------------------------------------------ allocators and the rest

template<class T, bool Goes>
struct numbered { // Tables can only take each other's memory if the numbers are the same.
    using value_type = T;
    using propagate_on_container_copy_assignment = std::bool_constant<Goes>;
    using propagate_on_container_move_assignment = std::bool_constant<Goes>;
    using propagate_on_container_swap = std::bool_constant<Goes>;
    using is_always_equal = std::false_type;
    template<class U> struct rebind { using other = numbered<U, Goes>; };
    int id;
    numbered(int id) : id(id) {}
    template<class U> numbered(const numbered<U, Goes>& o) : id(o.id) {}
    T* allocate(std::size_t n) {
        T* p = std::allocator<T>().allocate(n);
        owners()[p] = id;
        return p;
    }
    void deallocate(T* p, std::size_t n) {
        const auto i = owners().find(p);
        CHECK(i != owners().end() && i->second == id);
        owners().erase(i);
        std::allocator<T>().deallocate(p, n);
    }
    static std::map<const void*, int>& owners() {
        static std::map<const void*, int> o;
        return o;
    }
    friend bool operator==(const numbered&, const numbered&) = default;
};
template<bool Goes>
void allocators() {
    using alloc = numbered<std::string, Goes>;
    using table = vibes::unordered_multiset<std::string, std::hash<std::string>, std::equal_to<>, alloc>;
    for (int n : {0, 1, 3, 20, 300}) {
        const auto fill = [n](table& t) { for (int i = 0; i < n; ++i) t.insert(make<std::string>(i % 11)); };
        table a(alloc(1)), b(alloc(2));
        fill(a);
        table c(a, alloc(3)), d(std::move(a), alloc(4)), e(alloc(5));
        CHECK(c == d && c.get_allocator().id == 3 && d.get_allocator().id == 4);
        b.insert("old");
        b = c;
        CHECK(b == c && b.get_allocator().id == (Goes ? 3 : 2));
        e.insert("old");
        e = std::move(d);
        CHECK(e == c && e.get_allocator().id == (Goes ? 4 : 5));
        if constexpr (Goes) {
            b.swap(e);
            CHECK(b == e && b.get_allocator().id == 4);
        }
        fill(b);
        CHECK(b.size() == static_cast<std::size_t>(2 * n));
    }
}
void in_a_buffer() {
    std::pmr::monotonic_buffer_resource memory;
    vibes::pmr::unordered_multimap<std::pmr::string, int> t(&memory);
    for (int i = 0; i < 500; ++i) t.emplace("a key that needs memory of its own " + std::to_string(i % 50), i);
    CHECK(t.size() == 500 && t.begin()->first.get_allocator().resource() == &memory);
    CHECK(t.count("a key that needs memory of its own 7") == 10);
}

// What is written through a node handle must arrive, also where the compiler sees the whole way of the element.
// GCC once dropped it, because the element was made anew around its value.
struct several { long a, b, c; };
template<class Table>
#if defined(__GNUC__)
[[gnu::noinline]]
#endif
Table changed_on_the_way(Table& from, int key, long v) {
    auto node = from.extract(from.begin());
    node.key() = key;
    node.mapped() = several{v, v, v};
    Table to;
    to.insert(std::move(node));
    return to;
}
template<class Table>
void change_in_a_handle() {
    Table t;
    for (int i = 0; i < 40; ++i) t.insert({i, several{}});
    for (int i = 0; i < 40; ++i) {
        const Table one = changed_on_the_way(t, 100 + i, 7 + i);
        const auto at = one.find(100 + i);
        CHECK(at != one.end() && at->first == 100 + i && at->second.a == 7 + i && at->second.c == 7 + i);
    }
}
// Erasing one and inserting a range of one, again and again, must not rebuild a full table each time.
void short_ranges_into_a_full_table() {
    struct counting : std::pmr::memory_resource {
        int calls = 0;
        void* do_allocate(std::size_t n, std::size_t align) override {
            ++calls;
            return std::pmr::new_delete_resource()->allocate(n, align);
        }
        void do_deallocate(void* p, std::size_t n, std::size_t align) override { std::pmr::new_delete_resource()->deallocate(p, n, align); }
        bool do_is_equal(const std::pmr::memory_resource& o) const noexcept override { return this == &o; }
    } memory;
    vibes::pmr::unordered_multiset<int> t(&memory);
    t.reserve(2000);
    int n = 0;
    while (t.size() < t.bucket_count()) t.insert(n++);
    memory.calls = 0;
    for (int i = 0; i < 1000; ++i, ++n) {
        t.erase(i);
        t.insert(&n, &n + 1);
    }
    CHECK(memory.calls < 10 && t.size() == static_cast<std::size_t>(n - 1000));
}

struct any_case { // Compares and hashes texts without regard to upper case.
    using is_transparent = void;
    static char low(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; }
    std::size_t operator()(std::string_view s) const {
        std::size_t h = 7;
        for (char c : s) h = h * 31 + static_cast<unsigned char>(low(c));
        return h * 0x9e3779b97f4a7c15u;
    }
    bool operator()(std::string_view a, std::string_view b) const {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](char x, char y) { return low(x) == low(y); });
    }
};
void other_key_types() {
    vibes::unordered_multimap<std::string, int, any_case, any_case> t;
    for (int i = 0; i < 30; ++i) {
        t.emplace("Word" + std::to_string(i), i);
        t.emplace("wORD" + std::to_string(i), i);
        t.emplace("word" + std::to_string(i), i);
    }
    const std::string_view key = "WORD17";
    CHECK(t.count(key) == 3 && t.contains(key) && t.find(key)->second == 17);
    const auto [a, b] = t.equal_range(key);
    CHECK(std::distance(a, b) == 3 && std::all_of(a, b, [](const auto& e) { return e.second == 17; }));
    CHECK(!t.contains(std::string_view("word99")));
}
void guides() {
    const vibes::unordered_multiset a{1, 2, 2};
    static_assert(std::is_same_v<decltype(a), const vibes::unordered_multiset<int>>);
    const std::vector<std::pair<int, char>> v{{1, 'a'}, {1, 'b'}};
    const vibes::unordered_multimap b(v.begin(), v.end());
    static_assert(std::is_same_v<decltype(b), const vibes::unordered_multimap<int, char>>);
    const vibes::unordered_set c{1, 2, 2};
    const vibes::unordered_map d{std::pair{1, 'a'}, {2, 'b'}};
    static_assert(std::is_same_v<decltype(c), const vibes::unordered_set<int>> && std::is_same_v<decltype(d), const vibes::unordered_map<int, char>>);
    CHECK(a.count(2) == 2 && b.count(1) == 2 && c.size() == 2 && d.size() == 2);
}

} // namespace

int main() {
    if (in_part(0)) {
        random_changes<std::uint32_t, quick>();
        random_changes<std::uint64_t, same_for_all>();
        random_changes<short, slow>();
        nested();
    }
    if (in_part(1)) {
        random_changes<std::string, quick>();
        random_changes<own, quick>();
        random_changes<std::string, slow>();
    }
    if (in_part(2)) {
        random_changes<heavy, quick>();
        random_changes<wide, quick>();
#if defined(__cpp_exceptions)
        failures();
        failing_merges<vibes::unordered_multiset<risky_node, risky_node_hash_2, std::equal_to<>, faults::allocator<risky_node>>>();
        failing_merges<vibes::unordered_set<risky_node, risky_node_hash_2, std::equal_to<>, faults::allocator<risky_node>>>();
#endif
        allocators<true>();
        allocators<false>();
        in_a_buffer();
        change_in_a_handle<vibes::unordered_multimap<int, several>>();
        change_in_a_handle<vibes::unordered_map<int, several>>();
        short_ranges_into_a_full_table();
        other_key_types();
        guides();
    }
    if (in_part(3)) {
        follow<vibes::unordered_set<std::uint32_t>>();
        follow<vibes::unordered_set<std::string>>();
        follow<vibes::unordered_map<own, int, quick>>();
        follow<vibes::unordered_multiset<std::uint32_t>>();
        follow<vibes::unordered_multimap<std::string, int>>();
        follow<vibes::unordered_set<own, same_for_all>>();
        follow<vibes::unordered_multiset<own, same_for_all>>();
        follow<vibes::unordered_set<std::uint32_t, turned>>();
        follow<vibes::unordered_multiset<std::uint32_t, turned>>();
        follow<vibes::unordered_set<std::uint32_t, slow>>();
        follow<vibes::unordered_multiset<std::uint32_t, slow>>();
        compare<std::uint32_t, quick>();
        compare<std::string, quick>();
        compare<own, quick>();
        compare<own, same_for_all>();
        compare<std::uint32_t, slow>();
        rehash<std::uint32_t, quick>(20000);
        rehash<std::uint64_t, quick>(9000);
        rehash<own, quick>(20000);
        rehash<std::string, quick>(3000);
        rehash<std::uint32_t, slow>(400);
        rehash<own, same_for_all>(400);
        replace_one_by_one<std::uint32_t, quick>();
        replace_one_by_one<std::uint32_t, same_for_all>();
        replace_one_by_one<std::uint64_t, quick>();
        replace_one_by_one<std::uint64_t, same_for_all>();
        replace_one_by_one<std::string, quick>();
        change_while_walking<vibes::unordered_set<own, same_for_all>>();
        change_while_walking<vibes::unordered_multiset<own, same_for_all>>();
        change_while_walking<vibes::unordered_multiset<std::string, slow>>();
        change_while_walking<vibes::unordered_set<std::uint32_t, turned>>();
        change_while_walking<vibes::unordered_set<std::uint32_t>>();
        change_while_walking<vibes::unordered_set<std::string>>();
        change_while_walking<vibes::unordered_multiset<std::uint32_t>>();
        change_while_walking<vibes::unordered_multimap<std::string, int>>();
        walk_on_many_threads();
    }
}
