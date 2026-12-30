// Elements, arguments and allocators whose own code uses the container they are in:
// constructors, copies, destructors, conversions and allocations that add, erase, clear,
// look up or throw, several levels deep. std handles most of this, so ours has to.
#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include "keys.hpp"

#include <functional>
#include <map>
#include <memory_resource>
#include <stdexcept>
#include <vector>

namespace {

// What the running test does when an element is made, or destroyed. dying(serial) comes
// first when erase() destroys an element, as that is when it has to be gone from the list.
struct script {
    void (*make)() = nullptr;
    void (*end)(int serial) = nullptr;
} hooks;
int next_serial = 0;
struct thrown {};

// An element that calls the script. A map has it as its value, a set as its key.
template<std::size_t Align>
struct alignas(Align) busy {
    int key, serial;
    void run() const { if (hooks.make) hooks.make(); }
    busy() : key(0), serial(next_serial++) { run(); }
    busy(int s) : key(0), serial(s) { run(); }
    busy(int k, int s) : key(k), serial(s) { run(); }
    busy(const busy& o) : key(o.key), serial(o.serial) { run(); }
    busy(busy&& o) : key(o.key), serial(std::exchange(o.serial, -1)) { run(); }
    busy& operator=(const busy&) = default;
    busy& operator=(busy&&) = default;
    ~busy() { if (hooks.end) hooks.end(serial); }
    friend bool operator<(const busy& a, const busy& b) { return a.key < b.key; }
};
// An argument for a plain element that does so.
struct odd {
    int serial;
    operator int() const {
        if (hooks.make) hooks.make();
        return serial;
    }
};
template<class T> int serial_of(const T& v) {
    if constexpr (requires { v.serial; }) return v.serial;
    else if constexpr (requires { v.second; }) return serial_of(v.second);
    else return v;
}

// An allocator that does it whenever it is used.
template<class T>
struct nosy {
    using value_type = T;
    nosy() = default;
    template<class U> nosy(const nosy<U>&) {}
    T* allocate(std::size_t n) {
        if (hooks.make) hooks.make();
        T* p = std::allocator<T>().allocate(n);
        if (hooks.make) try { hooks.make(); } catch (...) { std::allocator<T>().deallocate(p, n); throw; }
        return p;
    }
    void deallocate(T* p, std::size_t n) {
        std::allocator<T>().deallocate(p, n);
        if (hooks.end) hooks.end(-1);
    }
    template<class U, class... A>
    void construct(U* p, A&&... a) {
        if (hooks.make) hooks.make();
        ::new (static_cast<void*>(p)) U(std::forward<A>(a)...);
    }
    template<class U>
    void destroy(U* p) {
        const int serial = serial_of(*p);
        std::destroy_at(p);
        if (hooks.end) hooks.end(serial);
    }
    friend bool operator==(const nosy&, const nosy&) { return true; }
};

// Random operations on C and on a model of plain numbers. An operation runs others in the
// middle of itself, on both. Its own effect reaches the model when std would show it.
template<class C>
struct play {
    static constexpr bool multi = C::multi;
    using Key = typename C::key_type;
    using value = typename C::value_type;
    static constexpr bool is_map = !std::is_same_v<Key, value>;
    // Whether the end of an element runs the script. Here, because MSVC needs it outside of functions.
    static constexpr bool tells = std::is_same_v<typename C::allocator_type, nosy<value>> || requires(value v) { v.serial; } || requires(value v) { v.second.serial; };
    using model_type = std::conditional_t<multi, std::multimap<int, int>, std::map<int, int>>;

    static inline C* s;
    static inline model_type* model;
    static inline std::mt19937_64 rng;
    static inline int range, depth, budget, ending;
    static inline bool erasing, frozen;   // Whether nested operations must not erase anything.
    static inline bool assigning; // The model doesn't know the new value before the operation is over.
    static inline std::vector<std::pair<int, int>> kept; // Nested operations must not erase keys from the first to the second.
    static inline std::map<int, const void*> addresses;
    static inline long nested, throws, duplicates;

    static int random(int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); }
    static Key key(int k) {
        if constexpr (std::is_same_v<Key, std::string>) {
            std::string t = k < 20 ? "" : "shared--prefix"; // In the order of k.
            for (int d = 100000; d; d /= 10) t += static_cast<char>('0' + k / d % 10);
            return t;
        } else return Key(k);
    }
    static int number(const Key& k) {
        if constexpr (std::is_same_v<Key, std::string>) return std::stoi(k.substr(k.size() - 6));
        else if constexpr (requires { k.key; }) return k.key;
        else return k;
    }
    static const Key& key_of(const value& v) {
        if constexpr (is_map) return v.first;
        else return v;
    }
    // Runs f without the script.
    template<class F>
    static decltype(auto) quietly(F f) {
        struct off {
            script saved = std::exchange(hooks, script{});
            ~off() { hooks = saved; }
        } o;
        return f();
    }
    static value make(int k, int serial) {
        return quietly([&]() -> value {
            if constexpr (is_map) return value(std::piecewise_construct, std::forward_as_tuple(key(k)), std::forward_as_tuple(serial));
            else return value(k, serial);
        });
    }
    static bool erasable(int k) { return std::none_of(kept.begin(), kept.end(), [&](auto r) { return r.first <= k && k <= r.second; }); }

    template<class T>
    struct restore {
        T& where;
        T saved = where;
        ~restore() { where = saved; }
    };
    static void on_make() { act(); }
    static void on_end(int serial) {
        bool listed = false;
        if (erasing) for (auto it = model->begin(); it != model->end(); ++it) if (it->second == serial) {
            model->erase(it);
            addresses.erase(serial);
            listed = true;
            break;
        }
        if (assigning && !listed) return;
        restore<int> e{ending};
        ++ending;
        restore<bool> f{frozen};
        frozen |= !listed; // The caller can't know what else is gone after an insertion.
        act();
    }
    static void act() {
        if (depth >= 5 || budget <= 0) return;
        restore<int> d{depth};
        restore<bool> e{erasing}, a{assigning};
        ++depth;
        erasing = assigning = false;
        for (int n = random(4) - 1; n > 0; --n) {
            --budget;
            ++nested;
            step();
        }
        if (!ending && random(12) == 0) {
            ++throws;
            throw thrown();
        }
    }

    static void compare() {
        CHECK(s->size() == model->size());
        auto it = std::as_const(*s).begin();
        for (const auto& [k, serial] : *model) {
            CHECK(it != s->end() && number(key_of(*it)) == k && serial_of(*it) == serial);
            CHECK(addresses.try_emplace(serial, std::addressof(*it)).first->second == std::addressof(*it));
            ++it;
        }
        CHECK(it == s->end());
    }

    static void step() {
        const std::size_t kept_before = kept.size();
        struct unkeep {
            std::size_t n;
            ~unkeep() { kept.resize(n); }
        } u{kept_before};
        const int op = random(100), k = random(range);
        if (op < 55) {
            try {
                add(k);
            } catch (const thrown&) {
                if (depth && !ending && random(2)) throw;
            }
        } else if (op < 80) {
            if (!frozen) remove(k);
        } else if (op < 81) {
            if (!frozen && kept.empty()) quietly([&] {
                model->clear();
                addresses.clear();
                s->clear();
            });
        } else if (op < 82) {
            if (!frozen && kept.empty() && !ending) replace();
        } else quietly([&] {
            const Key q = [&] { if constexpr (is_map) return key(k); else return Key(k, 0); }();
            const auto m = model->find(k);
            const auto f = s->find(q);
            CHECK((f == s->end()) == (m == model->end()) && s->contains(q) == (m != model->end()) && s->count(q) == model->count(k));
            if (f != s->end() && !multi) CHECK(serial_of(*f) == m->second);
            const auto l = s->lower_bound(q), h = s->upper_bound(q);
            const auto ml = model->lower_bound(k), mh = model->upper_bound(k);
            CHECK((l == s->end()) == (ml == model->end()) && (l == s->end() || serial_of(*l) == ml->second));
            CHECK((h == s->end()) == (mh == model->end()) && (h == s->end() || serial_of(*h) == mh->second));
            if (random(4) == 0) compare();
        });
    }

    // The whole contents come from another container. Copying runs no script here.
    static void replace() {
        quietly([&] {
            C other;
            model->clear();
            addresses.clear();
            for (int n = random(70); n > 0; --n) {
                const int k = random(range), serial = next_serial++;
                other.insert(make(k, serial));
                model->emplace(k, serial);
            }
            if (random(2)) *s = other;
            else {
                s->clear();
                s->insert(other.begin(), other.end());
            }
            compare();
        });
    }

    static void add(int k) {
        int serial = next_serial++;
        // With a hint, the element it means has to stay.
        const bool hinted = random(3) == 0;
        auto hint = s->cend();
        auto model_hint = model->cend();
        if (hinted && !model->empty() && random(3)) {
            const int h = random(2) ? k : random(range);
            model_hint = std::as_const(*model).lower_bound(h);
            if (model_hint != model->cend()) {
                kept.emplace_back(model_hint->first, model_hint->first);
                hint = std::next(s->cbegin(), std::distance(model->cbegin(), model_hint));
            }
        }
        const bool there = !multi && model->contains(k);
        const auto finish = [&](auto r, bool assigned = false) {
            typename C::const_iterator it;
            bool fresh = !model->contains(k);
            if constexpr (requires { r.first; }) {
                it = r.first;
                CHECK(r.second == fresh);
            } else it = r;
            duplicates += !there && !multi && !fresh;
            if (multi) fresh = true;
            CHECK(it != s->end() && number(key_of(*it)) == k);
            if (fresh) {
                if (hinted) model->emplace_hint(model_hint, k, serial_of(*it));
                else model->emplace(k, serial_of(*it));
            } else if (assigned) {
                addresses.erase(model->find(k)->second);
                model->find(k)->second = serial;
            }
            if (!multi) CHECK(serial_of(*it) == model->find(k)->second);
        };
        if constexpr (is_map) {
            using M = typename value::second_type;
            using arg = std::conditional_t<std::is_same_v<M, int>, odd, int>;
            const Key q = key(k);
            const arg a{serial};
            const int form = random(multi ? 5 : 8);
            if (form == 0) return hinted ? finish(s->emplace_hint(hint, q, a)) : finish(s->emplace(q, a));
            if (form == 1) {
                const auto t = std::forward_as_tuple(q);
                return hinted ? finish(s->emplace_hint(hint, std::piecewise_construct, t, std::forward_as_tuple(a)))
                    : finish(s->emplace(std::piecewise_construct, t, std::forward_as_tuple(a)));
            }
            if (form == 2) {
                const value v = make(k, serial);
                return hinted ? finish(s->insert(hint, v)) : finish(s->insert(v));
            }
            if (form == 3) return hinted ? finish(s->insert(hint, make(k, serial))) : finish(s->insert(make(k, serial)));
            if (form == 4) {
                const std::pair<Key, arg> p(q, a);
                if constexpr (std::is_constructible_v<value, const std::pair<Key, arg>&>) return hinted ? finish(s->insert(hint, p)) : finish(s->insert(p));
            }
            if constexpr (!multi) {
                if (form == 5 && !std::is_same_v<M, int>) {
                    (*s)[q];
                    return finish(std::pair(s->find(q), !model->contains(k)));
                }
                if (form == 6) {
                    restore<bool> r{assigning};
                    assigning = true;
                    if (there) kept.emplace_back(k, k);
                    if (hinted) return finish(s->insert_or_assign(hint, q, a), true);
                    return finish(s->insert_or_assign(q, a), true);
                }
                return hinted ? finish(s->try_emplace(hint, q, a)) : finish(s->try_emplace(q, a));
            }
        } else {
            const int form = random(3);
            if (form == 0) return hinted ? finish(s->emplace_hint(hint, k, serial)) : finish(s->emplace(k, serial));
            value v = make(k, serial);
            if (form == 1) hinted ? finish(s->insert(hint, std::as_const(v))) : finish(s->insert(std::as_const(v)));
            else hinted ? finish(s->insert(hint, std::move(v))) : finish(s->insert(std::move(v)));
        }
    }

    static void remove(int k) {
        const auto m = model->lower_bound(k);
        if (m == model->end()) return;
        // Whole containers are cleared, during which std allows nothing.
        const auto whole = [&](auto from, auto to) { return from == model->begin() && to == model->end(); };
        const auto run = [&](auto from, auto to, auto f) {
            for (auto it = from; it != to; ++it) if (!erasable(it->first)) return;
            if (from == to) return;
            // What is inserted in between can become the next one to erase.
            kept.emplace_back(from->first, to == model->end() ? std::numeric_limits<int>::max() : to->first);
            restore<bool> e{erasing};
            erasing = true;
            if (whole(from, to) || !tells) {
                for (auto it = from; it != to; ++it) addresses.erase(it->second);
                model->erase(from, to);
                quietly(f);
            } else f();
        };
        const auto at = [&](auto it) { return std::next(s->cbegin(), std::distance(model->begin(), it)); };
        const auto address = [&](auto it) { return it == model->end() ? nullptr : static_cast<const void*>(std::addressof(*at(it))); };
        const auto is = [&](auto it, const void* next) { CHECK(next ? std::addressof(*it) == next : it == s->end()); };
        switch (random(3)) {
        case 0: {
            const auto [from, to] = model->equal_range(m->first);
            const Key q = quietly([&] { if constexpr (is_map) return key(m->first); else return Key(m->first, 0); });
            run(from, to, [&] { s->erase(q); });
            break;
        }
        case 1: {
            const void* next = address(std::next(m));
            run(m, std::next(m), [&, it = at(m)] { is(s->erase(it), next); });
            break;
        }
        default: {
            auto to = m;
            for (int n = random(12); n > 0 && to != model->end(); --n) ++to;
            const void* next = address(to);
            run(m, to, [&, a = at(m), b = at(to)] { is(s->erase(a, b), next); });
        }
        }
    }

    static void run(std::uint64_t seed, int keys, int steps) {
        C container;
        model_type m;
        s = &container;
        model = &m;
        rng.seed(seed);
        range = keys;
        depth = ending = 0;
        erasing = assigning = frozen = false;
        kept.clear();
        addresses.clear();
        for (int i = 0; i < steps; ++i) {
            budget = i % 64 ? 12 : 120;
            hooks = {on_make, on_end};
            step();
            hooks = {};
            CHECK(depth == 0 && kept.empty());
            if (keys < 100 || i % 16 == 0) {
                compare();
                check_tree(container);
            }
        }
    }
    static void all(std::uint64_t seed) {
        nested = throws = duplicates = 0;
        const int scale = sanitized ? 1 : 2;
        for (int keys : {1, 3, 9, 40, 60, 90}) for (int i = 0; i < 4 * scale; ++i) run(seed++, keys, 3000);
        for (int i = 0; i < 2 * scale; ++i) run(seed++, 1500, 15000);
        CHECK(nested > 10000 && throws > 100 && (multi || duplicates > 100));
    }
};

// A chain of elements, each of which adds the one before it from its constructor. At the
// bottom, something happens to the container while no element above it is listed yet.
template<template<class...> class Map>
struct chain {
    struct node;
    using map = Map<int, node>;
    static inline map* all;
    static inline std::function<void()> bottom;
    struct node {
        int below;
        node(int n) : below(n) {
            if (n > 0) all->emplace(n - 1, n - 1);
            else if (bottom) bottom();
        }
    };
    static void run() {
        for (int n : {0, 1, 2, 3, 4, 7, 8, 15, 16, 31, 32, 47, 48, 49, 50, 100, 1000, 5000}) {
            for (int before : {0, 1, 5, 47, 48, 49, 200, 2000}) for (int way = 0; way < 6; ++way) {
                map m;
                all = &m;
                bottom = {};
                for (int i = 0; i < before; ++i) m.emplace(-1 - i, 0);
                m.erase(0);
                const std::size_t others = m.size();
                bottom = [&] {
                    CHECK(m.size() == others && m.find(1) == m.end() && m.lower_bound(0) == m.end());
                    if (way == 1) throw thrown();
                    if (way == 2) m.clear();
                    if (way == 3) while (!m.empty()) m.erase(m.begin());
                    if (way == 5) m = map();
                    if (way == 4) {
                        const map other(m);
                        m = other;
                    }
                    CHECK(m.empty() == (way == 2 || way == 3 || way == 5 || others == 0) && (m.begin() == m.end()) == m.empty());
                };
                bool threw = false;
                try {
                    m.emplace(n, n);
                } catch (const thrown&) {
                    threw = true;
                }
                CHECK(threw == (way == 1));
                check_tree(m);
                const std::size_t left = way == 2 || way == 3 || way == 5 ? 0 : others;
                CHECK(m.size() == left + (threw ? 0 : static_cast<std::size_t>(n) + 1));
                for (int i = 0; i <= n; ++i) CHECK(m.count(i) == !threw);
                bottom = {};
                m.emplace(-1000, 0);
                check_tree(m);
            }
        }
    }
};

// Destructors that erase what they own from the same map, as in a table of nodes.
struct table {
    struct node {
        table* in;
        int child;
        node(table* t, int c) : in(t), child(c) {}
        node(const node&) = delete;
        ~node() { if (!in->closing && child >= 0) in->all.erase(child); }
    };
    vibes::map<int, node> all;
    bool closing = false;
    ~table() { closing = true; }
};
[[maybe_unused]] void owners() {
    for (int n : {1, 2, 10, 48, 49, 500, 3000}) {
        table t;
        for (int i = 0; i <= n; ++i) t.all.try_emplace(i, &t, i == n ? -1 : i - 1);
        t.all.erase(n / 2);
        check_tree(t.all);
        CHECK(t.all.size() == static_cast<std::size_t>(n - n / 2) && !t.all.contains(n / 2));
        if (n < 3) continue;
        t.all.erase(t.all.find(n - 1), t.all.find(n));
        check_tree(t.all);
        CHECK(t.all.size() == 1);
    }
}

// Ranges and copies whose elements add others, to the container or to the source.
[[maybe_unused]] void many() {
    static vibes::map<int, busy<8>>* to;
    static int extra;
    const auto add = +[] { if (extra) to->try_emplace(--extra, -1); };
    for (int n : {1, 2, 5, 40, 48, 60, 400}) for (int before : {0, 3, 48, 100}) {
        std::vector<std::pair<const int, int>> from;
        for (int i = 0; i < n; ++i) from.emplace_back(10000 + i, i);
        vibes::map<int, busy<8>> m;
        for (int i = 0; i < before; ++i) m.try_emplace(20000 + i, 0);
        to = &m;
        extra = 500;
        hooks.make = add;
        m.insert(from.begin(), from.end());
        hooks = {};
        check_tree(m);
        CHECK(m.size() == static_cast<std::size_t>(n + before + (500 - extra)));
        for (int i = 0; i < n; ++i) CHECK(m.at(10000 + i).serial == i);
        for (int i = extra; i < 500; ++i) CHECK(m.contains(i));

        const std::size_t old = m.size();
        extra = 500 + 200;
        const int first = extra;
        hooks.make = add;
        vibes::map<int, busy<8>> copy(m);
        hooks = {};
        check_tree(copy);
        check_tree(m);
        CHECK(copy.size() >= old && m.size() >= old && extra < first);
        for (const auto& [k, v] : copy) CHECK(m.at(k).serial == v.serial);
    }
}

// Small maps assigned to each other, which may keep their memory, while elements change them.
struct assigned {
    using map = vibes::map<int, busy<8>>;
    static inline map *to, *from;
    static inline int wait, more, last;

    static void fill(map& m, int first, int n) { for (int i = 0; i < n; ++i) m.try_emplace(first + i, i); }
    static void change_source() {
        if (--wait) return;
        hooks = {};
        if (more) fill(*from, 200, more);
        else from->erase(from->upper_bound(last), from->end()); // Not the one that is being copied.
    }
    static void assign() {
        hooks = {};
        *to = *from;
    }
    static void check(const map& m) {
        check_tree(m);
        for (const auto& [k, v] : m) CHECK(m.contains(k) && v.serial >= 0);
    }
    static void run() {
        for (int n = 1; n < 10; ++n) for (int m = 1; m < 10; ++m) {
            map a, b;
            to = &a;
            from = &b;
            const auto start = [&] {
                a.clear();
                b.clear();
                fill(a, 0, n);
                fill(b, 100, m);
            };
            const auto finish = [&](std::size_t size) {
                hooks = {};
                check(a);
                check(b);
                CHECK(a.size() == size && a.contains(100));
                fill(a, 300, 60);
                check(a);
            };
            for (int at = 1; at <= m; ++at) for (int by : {0, 3, 20, 80}) { // A copy changes b.
                start();
                wait = at;
                last = 99 + at;
                more = by;
                hooks.make = change_source;
                a = b;
                finish(a.size());
                CHECK(!a.contains(0));
            }
            for (int by : {3, 20, 80}) { // An element that a had changes b.
                start();
                wait = n;
                more = by;
                hooks.end = [](int) { change_source(); };
                a = b;
                finish(static_cast<std::size_t>(m + by));
            }
            start(); // a gets b while an element is made, and while one is erased.
            hooks.make = assign;
            a.try_emplace(50, 1);
            finish(static_cast<std::size_t>(m) + 1);
            start();
            last = a.at(0).serial;
            hooks.end = [](int serial) { if (serial == last) assign(); };
            a.erase(0);
            finish(static_cast<std::size_t>(m));
        }
    }
};

template<class T>
using nosy_map = vibes::map<int, T, std::less<int>, nosy<std::pair<const int, T>>>;
template<class T>
using pool_map = vibes::map<int, T, std::less<int>, std::pmr::polymorphic_allocator<std::pair<const int, T>>>;

} // namespace

int main() {
    if constexpr (in_part(0)) {
        play<vibes::map<int, busy<8>>>::all(1);
        play<vibes::map<int, int>>::all(100);
        play<vibes::set<busy<4>>>::all(200);
        chain<vibes::map>::run();
        owners();
    }
    if constexpr (in_part(1)) {
        play<vibes::multimap<int, busy<8>>>::all(300);
        play<vibes::multiset<busy<4>>>::all(400);
        play<vibes::map<std::string, busy<8>>>::all(500);
        many();
        assigned::run();
    }
    if constexpr (in_part(2)) {
        play<nosy_map<busy<8>>>::all(600);
        play<nosy_map<int>>::all(700);
        play<vibes::map<std::string, int>>::all(800);
        play<pool_map<busy<8>>>::all(850);
    }
    if constexpr (in_part(3)) {
        play<vibes::map<int, busy<64>>>::all(900); // Has no small form.
        play<vibes::multimap<std::string, busy<8>>>::all(1000);
        play<vibes::set<busy<4>, std::less<busy<4>>, nosy<busy<4>>>>::all(1100);
        play<vibes::multimap<int, int, std::less<int>, nosy<std::pair<const int, int>>>>::all(1200);
        chain<vibes::multimap>::run();
    }
}
