// Elements, arguments and allocators whose own code uses the table they are in: constructors,
// copies, destructors, conversions and allocations that add, erase, clear, look up or throw,
// several levels deep. std::unordered_map::emplace allows most of this.
#include "inspect.hpp"

#include <array>
#include <functional>
#include <memory_resource>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#ifndef VIBES_TEST_PART
constexpr bool in_part(int) { return true; }
#else
constexpr bool in_part(int part) { return part == VIBES_TEST_PART; }
#endif

namespace {

using vibes::detail::hashing::inspect;

// What the running test does when an element is made, or destroyed.
struct script {
    void (*make)() = nullptr;
    void (*end)(int serial) = nullptr;
} hooks;
int next_serial = 0;
struct thrown {};

// An element that calls the script. A map has it as its value, a set as its key. One that was
// moved from has no serial, and is destroyed in silence.
template<std::size_t Size, bool Stays = false>
struct busy {
    int key, serial;
    std::array<char, Size - 8> more{};
    void run() const { if (hooks.make) hooks.make(); }
    busy() : key(0), serial(next_serial++) { run(); }
    busy(int s) : key(0), serial(s) { run(); }
    busy(int k, int s) : key(k), serial(s) { run(); }
    busy(const busy& o) : key(o.key), serial(o.serial) { run(); }
    busy(busy&& o) noexcept(!Stays) : key(o.key), serial(std::exchange(o.serial, -1)) { if constexpr (Stays) run(); }
    busy& operator=(const busy&) = default;
    busy& operator=(busy&&) = default;
    ~busy() { if (hooks.end && serial >= 0) hooks.end(serial); }
    friend bool operator==(const busy& a, const busy& b) { return a.key == b.key; }
};
// An argument for a plain element that does so.
struct odd {
    int serial;
    operator int() const {
        if (hooks.make) hooks.make();
        return serial;
    }
};
struct by_key {
    template<class T> std::size_t operator()(const T& v) const noexcept { return static_cast<std::size_t>(v.key); }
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
    using Key = typename C::key_type;
    using value = typename C::value_type;
    static constexpr bool is_map = !std::is_same_v<Key, value>;
    // Whether the end of an element runs the script. Here, because MSVC needs it outside of functions.
    static constexpr bool tells = std::is_same_v<typename C::allocator_type, nosy<value>> || requires(value v) { v.serial; } || requires(value v) { v.second.serial; };
    static constexpr bool stable = requires(const C& c) { c.bucket_count(); c.begin(0); }; // Elements never move.
    static constexpr bool walks = requires(const C& c) { c.begin(); };

    static inline C* s;
    static inline std::map<int, int>* model;
    static inline std::mt19937_64 rng;
    static inline int range, depth, budget, ending;
    static inline bool erasing, frozen;   // Whether nested operations must not erase anything.
    static inline bool assigning; // The model doesn't know the new value before the operation is over.
    static inline std::vector<int> kept; // Nested operations must not erase these keys.
    static inline std::map<int, const void*> addresses;
    static inline long nested, throws, duplicates;

    static int random(int n) { return static_cast<int>(rng() % static_cast<unsigned>(n)); }
    static Key key(int k) {
        if constexpr (std::is_same_v<Key, std::string>) return "a key that is long enough for the heap " + std::to_string(k);
        else return Key(k);
    }
    static int number(const Key& k) {
        if constexpr (std::is_same_v<Key, std::string>) return std::stoi(k.substr(k.rfind(' ')));
        else if constexpr (requires { k.key; }) return k.key;
        else return k;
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
    static Key search_for(int k) {
        return quietly([&] {
            if constexpr (is_map || std::is_same_v<Key, std::string>) return key(k);
            else return Key(k, 0);
        });
    }
    static value make(int k, int serial) {
        return quietly([&]() -> value {
            if constexpr (is_map) return value(std::piecewise_construct, std::forward_as_tuple(key(k)), std::forward_as_tuple(serial));
            else return value(k, serial);
        });
    }
    static bool erasable(int k) { return std::find(kept.begin(), kept.end(), k) == kept.end(); }
    // The serial number of the element with this key.
    static std::optional<int> look(int k) {
        return quietly([&]() -> std::optional<int> {
            const Key q = search_for(k);
            if constexpr (walks) {
                const auto it = std::as_const(*s).find(q);
                if (it == s->end()) return {};
                return serial_of(*it);
            } else {
                const auto p = std::as_const(*s).get(q);
                if (!p) return {};
                return serial_of(*p);
            }
        });
    }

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
        CHECK(s->size() == model->size() && s->empty() == model->empty());
        std::size_t seen = 0;
        const auto one = [&](const Key& k, const auto& element) {
            ++seen;
            const auto it = model->find(number(k));
            CHECK(it != model->end() && it->second == serial_of(element));
            if constexpr (stable) CHECK(addresses.try_emplace(it->second, std::addressof(element)).first->second == std::addressof(element));
        };
        if constexpr (walks) for (auto it = std::as_const(*s).begin(); it != std::as_const(*s).end(); ++it) {
            if constexpr (is_map) one(it->first, it->second);
            else one(*it, *it);
        } else s->for_each([&](const Key& k, const auto&... v) { if constexpr (is_map) one(k, v...); else one(k, k); });
        CHECK(seen == model->size());
        for (const auto& [k, serial] : *model) CHECK(look(k) == serial);
    }

    static void step() {
        struct unkeep {
            std::size_t n = kept.size();
            ~unkeep() { kept.resize(n); }
        } u;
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
                if (random(2)) s->clear();
                else *s = C();
            });
        } else if (op < 82) {
            if (!frozen && kept.empty() && !ending) replace();
        } else if (op < 85) quietly([&] {
            if (random(2)) s->reserve(static_cast<std::size_t>(random(200)));
            else s->rehash(0);
        });
        else quietly([&] {
            const auto m = model->find(k);
            CHECK(look(k) == (m == model->end() ? std::nullopt : std::optional(m->second)) && s->contains(search_for(k)) == (m != model->end()));
            if (random(8) == 0) compare();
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
                if constexpr (walks) s->insert(other.begin(), other.end());
                else other.for_each([&](const auto&... e) { s->emplace(e...); });
            }
            compare();
        });
    }

    static void add(int k) {
        const int serial = next_serial++;
        const bool there = model->contains(k);
        const auto finish = [&](const auto& r, bool assigned = false) {
            const bool fresh = !model->contains(k);
            if constexpr (requires { r.second; }) CHECK(r.second == fresh);
            else CHECK(r == fresh);
            duplicates += !there && !fresh;
            const std::optional<int> now = look(k);
            CHECK(now);
            if constexpr (walks) CHECK(quietly([&] { return serial_of(*r.first); }) == *now);
            if (fresh) model->emplace(k, *now);
            else if (assigned) {
                addresses.erase(model->find(k)->second);
                model->find(k)->second = serial;
            }
            CHECK(*now == model->find(k)->second);
        };
        if constexpr (is_map) {
            using M = typename value::second_type;
            using arg = std::conditional_t<std::is_same_v<M, int>, odd, int>;
            const Key q = key(k);
            const arg a{serial};
            switch (random(8)) {
            case 0: return finish(s->emplace(q, a));
            case 1: return finish(s->emplace(std::piecewise_construct, std::forward_as_tuple(q), std::forward_as_tuple(a)));
            case 2: {
                const value v = make(k, serial);
                return finish(s->insert(v));
            }
            case 3: return finish(s->insert(make(k, serial)));
            case 4: return finish(s->insert(std::pair<Key, arg>(q, a)));
            case 5:
                if constexpr (!std::is_same_v<M, int>) {
                    M& made = (*s)[q];
                    CHECK(look(k) == made.serial);
                    if (model->contains(k)) CHECK(made.serial == model->find(k)->second);
                    else model->emplace(k, made.serial);
                    return;
                }
                [[fallthrough]];
            case 6: {
                restore<bool> r{assigning};
                assigning = true;
                if (there) kept.push_back(k);
                return finish(s->insert_or_assign(q, a), true);
            }
            default: return finish(s->try_emplace(q, a));
            }
        } else {
            const int form = random(3);
            if (form == 0) return finish(s->emplace(k, serial));
            value v = make(k, serial);
            if (form == 1) finish(s->insert(std::as_const(v)));
            else finish(s->insert(std::move(v)));
        }
    }

    static void remove(int k) {
        restore<bool> e{erasing};
        const auto run = [&](auto f) {
            erasing = true;
            if (tells) return f();
            quietly([&] {
                f();
                std::erase_if(*model, [](const auto& e) { return !look(e.first); });
                std::erase_if(addresses, [](const auto& a) { return std::none_of(model->begin(), model->end(), [&](const auto& e) { return e.second == a.first; }); });
            });
        };
        if (!erasable(k)) return;
        const std::size_t there = model->contains(k);
        if (!walks || random(3) == 0) {
            const Key q = search_for(k); // Not in the lambda, because a copy of it could run the script.
            return run([&] { CHECK(static_cast<std::size_t>(s->erase(q)) == there); });
        }
        if constexpr (walks) {
            auto it = quietly([&] { return s->find(search_for(k)); });
            if (it == s->end()) return;
            // The next one has to stay, as in std.
            auto next = std::next(it);
            const auto number_at = [&](const auto& i) { return quietly([&] { if constexpr (is_map) return number((*i).first); else return number(*i); }); };
            const auto keep = [&] { if (next != s->end()) kept.push_back(number_at(next)); };
            if (random(2)) {
                keep();
                const int after = next == s->end() ? -1 : number_at(next);
                return run([&] {
                    const auto r = s->erase(it);
                    CHECK((r == s->end()) == (after < 0) && (after < 0 || number_at(r) == after));
                });
            }
            if constexpr (stable) {
                for (int n = random(12); n > 0 && next != s->end(); --n) ++next;
                for (auto i = it; i != next; ++i) if (!erasable(number_at(i))) return;
                // What is inserted in between can become the next one to erase.
                restore<bool> f{frozen};
                frozen = true;
                run([&] { CHECK(s->erase(it, next) == next); });
            }
        }
    }

    static void run(std::uint64_t seed, int keys, int steps) {
        C container;
        std::map<int, int> m;
        s = &container;
        model = &m;
        rng.seed(seed);
        range = keys;
        depth = ending = 0;
        erasing = assigning = frozen = false;
        kept.clear();
        for (int i = 0; i < steps; ++i) {
            budget = i % 64 ? 12 : 120;
            hooks = {on_make, on_end};
            step();
            hooks = {};
            CHECK(depth == 0 && kept.empty());
            if (keys < 100 || i % 16 == 0) {
                compare();
                inspect::check(container);
            }
        }
        addresses.clear();
        model = nullptr;
        s = nullptr;
    }
    static void all(std::uint64_t seed) {
        nested = throws = duplicates = 0;
        for (int keys : {1, 3, 6, 9, 20, 60, 90}) for (int i = 0; i < 4; ++i) run(seed++, keys, 2000);
        for (int i = 0; i < 2; ++i) run(seed++, 1500, 12000);
        CHECK(nested > 10000 && throws > 100 && duplicates > 100);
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
        for (int n : {0, 1, 2, 3, 4, 7, 8, 15, 16, 31, 50, 100, 1000, 3000}) {
            for (int before : {0, 1, 4, 5, 13, 14, 200}) for (int way = 0; way < 6; ++way) {
                map m;
                all = &m;
                bottom = {};
                for (int i = 0; i < before; ++i) m.emplace(-1 - i, 0);
                m.erase(0);
                const std::size_t others = m.size();
                bottom = [&] {
                    CHECK(m.size() == others && !m.contains(1));
                    if (way == 1) throw thrown();
                    if (way == 2) m.clear();
                    if (way == 3) for (int i = 0; i < before; ++i) m.erase(-1 - i);
                    if (way == 5) m = map();
                    if (way == 4) {
                        const map other(m);
                        m = other;
                    }
                };
                bool threw = false;
                try {
                    m.emplace(n, n);
                } catch (const thrown&) {
                    threw = true;
                }
                CHECK(threw == (way == 1));
                inspect::check(m);
                const std::size_t left = way == 2 || way == 3 || way == 5 ? 0 : others;
                CHECK(m.size() == left + (threw ? 0 : static_cast<std::size_t>(n) + 1));
                for (int i = 0; i <= n; ++i) CHECK(m.count(i) == !threw);
                bottom = {};
                m.emplace(-1000, 0);
                inspect::check(m);
                all = nullptr;
            }
        }
    }
};

// Destructors that erase what they own from the same map, as in a table of nodes.
template<template<class...> class Map>
struct table {
    struct node {
        table* in;
        int child;
        node(table* t, int c) : in(t), child(c) {}
        node(node&& o) noexcept : in(o.in), child(std::exchange(o.child, -1)) {}
        ~node() { if (child >= 0 && !in->closing) in->all.erase(child); }
    };
    Map<int, node> all;
    bool closing = false;
    ~table() { closing = true; }
    static void run() {
        for (int n : {1, 2, 3, 4, 5, 10, 48, 49, 500, 3000}) {
            table t;
            for (int i = 0; i <= n; ++i) t.all.try_emplace(i, &t, i == n ? -1 : i - 1);
            t.all.erase(n / 2);
            inspect::check(t.all);
            CHECK(t.all.size() == static_cast<std::size_t>(n - n / 2) && !t.all.contains(n / 2) && t.all.contains(n));
            if (n > 2) CHECK(erase_if(t.all, [&](const auto& e) { return e.first == n - 1; }) > 0 && t.all.size() == 1);
            inspect::check(t.all);
        }
    }
};

// Copying elements that add others, to the container or to the source.
[[maybe_unused]] void many() {
    static vibes::unordered_map<int, busy<8>>* to;
    static int extra;
    const auto add = +[] { if (extra) to->try_emplace(--extra, -1); };
    for (int n : {1, 2, 5, 40, 48, 60, 400}) for (int before : {0, 3, 48, 100}) {
        std::vector<std::pair<const int, int>> from;
        for (int i = 0; i < n; ++i) from.emplace_back(10000 + i, i);
        vibes::unordered_map<int, busy<8>> m;
        for (int i = 0; i < before; ++i) m.try_emplace(20000 + i, 0);
        to = &m;
        extra = 500;
        hooks.make = add;
        m.insert(from.begin(), from.end());
        hooks = {};
        inspect::check(m);
        CHECK(m.size() == static_cast<std::size_t>(n + before + (500 - extra)));
        for (int i = 0; i < n; ++i) CHECK(m.at(10000 + i).serial == i);
        for (int i = extra; i < 500; ++i) CHECK(m.contains(i));

        const std::size_t old = m.size();
        extra = 700;
        hooks.make = add;
        const vibes::unordered_map<int, busy<8>> copy(m);
        hooks = {};
        to = nullptr;
        inspect::check(copy);
        inspect::check(m);
        CHECK(copy.size() >= old && m.size() >= old && extra < 700);
        for (const auto& [k, v] : copy) CHECK(m.at(k).serial == v.serial);
    }
}

template<class T, class H = std::hash<T>> using nosy_set = vibes::unordered_set<T, H, std::equal_to<T>, nosy<T>>;
template<class K, class T> using nosy_map = vibes::unordered_map<K, T, std::hash<K>, std::equal_to<K>, nosy<std::pair<const K, T>>>;
template<class K, class T> using pool_map = vibes::unordered_map<K, T, std::hash<K>, std::equal_to<K>, std::pmr::polymorphic_allocator<std::pair<const K, T>>>;

} // namespace

int main() {
    if constexpr (in_part(0)) {
        play<vibes::unordered_map<int, busy<8>>>::all(1);
        play<vibes::unordered_map<int, busy<600, true>>>::all(100); // One in each block.
        play<vibes::unordered_map<int, int>>::all(200);
        chain<vibes::unordered_map>::run();
        table<vibes::unordered_map>::run();
        many();
    }
    if constexpr (in_part(1)) {
        play<vibes::unordered_map<std::string, busy<8, true>>>::all(300);
        play<vibes::unordered_map<std::string, int>>::all(400);
        play<vibes::unordered_set<busy<8>, by_key>>::all(500);
    }
    if constexpr (in_part(2)) {
        play<nosy_map<int, busy<8>>>::all(600);
        play<nosy_map<std::string, int>>::all(700);
        play<nosy_set<busy<8, true>, by_key>>::all(800);
        play<pool_map<int, busy<16>>>::all(900);
    }
}
