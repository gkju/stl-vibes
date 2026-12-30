// fastbufferset and fastbuffermap against std::set and std::map. Most steps leave
// changes waiting, and lookups must see them.
#include <vibes/fastbuffer.hpp>

#include "arguments.hpp"
#include "unsorted.hpp"

#include <functional>
#include <map>
#include <memory>
#include <new>
#include <random>
#include <set>
#include <thread>
#include <vector>

namespace {

template<class V>
V make_value(std::uint64_t r) {
    if constexpr (std::is_same_v<V, std::string>) return std::to_string(r) + (r % 2 ? " and more than fits in place" : "");
    else if constexpr (std::is_same_v<V, std::unique_ptr<int>>) return std::make_unique<int>(static_cast<int>(r));
    else return static_cast<V>(r);
}
bool alike(const auto& a, const auto& b) { return a == b; }
bool alike(const std::unique_ptr<int>& a, const std::unique_ptr<int>& b) { return *a == *b; }

template<class K>
K any_key(std::mt19937_64& rng, std::uint64_t range) {
    if constexpr (std::is_same_v<K, std::string>) return make_key<K>(rng() % range);
    else return static_cast<K>(rng() % range);
}

// range is how many keys there are to choose from. A small one makes several changes to
// the same key wait at once, and empties leaves often.
template<class K, class C = std::less<K>>
void sets(std::uint64_t seed, std::uint64_t range, int steps = 300000) {
    vibes::fastbufferset<K, C> f;
    std::set<K, C> model;
    std::mt19937_64 rng(seed);
    const auto walk = [&](const auto& s) {
        auto m = model.begin();
        s.for_each([&](const K& k) { CHECK(m != model.end() && k == *m); ++m; });
        CHECK(m == model.end() && s.size() == model.size() && s.empty() == model.empty());
        check_tree(s);
    };
    for (int step = 0; step < steps; ++step) {
        const unsigned adding = step / (steps / 8 + 1) % 2 == 0 ? 60 : 30; // The size goes up and down.
        const unsigned op = static_cast<unsigned>(rng() % 100);
        const K k = any_key<K>(rng, range);
        if (op < adding) f.only_insert(k), model.insert(k);
        else if (op < 85) f.only_erase(k), model.erase(k);
        else if (op < 97) CHECK(f.contains(k) == (model.count(k) != 0));
        else if (rng() % 16) continue;
        else switch (rng() % 12) {
        case 0: CHECK(f.insert(k) == model.insert(k).second); break;
        case 1: CHECK(f.erase(k) == (model.erase(k) != 0)); break;
        case 2: CHECK(f.size() == model.size()); break;
        case 3: {
            const auto p = f.find(k);
            CHECK(bool(p) == (model.count(k) != 0) && (!p || *p == k));
            break;
        }
        case 4: {
            const auto m = model.lower_bound(k), n = model.upper_bound(k);
            auto p = f.lower_bound(k);
            CHECK(p ? m != model.end() && *p == *m : m == model.end());
            p = f.upper_bound(k);
            CHECK(p ? n != model.end() && *p == *n : n == model.end());
            break;
        }
        case 5: CHECK(model.empty() ? !f.first() && !f.last() : *f.first() == *model.begin() && *f.last() == *model.rbegin()); break;
        case 6: { // Changes that wait go along.
            const auto copy = f;
            walk(copy);
            CHECK(copy == f);
            break;
        }
        case 7: {
            auto taken = std::move(f);
            CHECK(f.empty() && !f.contains(k));
            f.only_insert(k);
            f = std::move(taken);
            CHECK(taken.empty());
            break;
        }
        case 8: {
            vibes::fastbufferset<K, C> other;
            other.only_insert(k);
            swap(f, other);
            CHECK(f.contains(k));
            f.only_erase(k);
            CHECK(f.empty() && f.size() == 0);
            f.swap(other);
            break;
        }
        case 9: f.sort_leaves(); break;
        case 10: f.settle(); break;
        case 11: if (rng() % 8 == 0) {
            int turn = 0;
            const std::size_t before = model.size();
            CHECK(erase_if(f, [&](const K&) { return turn++ % 2; }) == before / 2);
            turn = 0;
            for (auto m = model.begin(); m != model.end();) m = turn++ % 2 ? model.erase(m) : std::next(m);
        } else if (rng() % 8 == 0) {
            f.clear();
            model.clear();
            CHECK(!f.contains(k));
        }
        }
        if (step % 997 == 0) check_tree(f); // Doesn't settle.
        if (step % 9973 == 0) walk(f);
    }
    walk(f);
    while (!model.empty()) { // Down to nothing.
        const K k = *model.begin();
        f.only_erase(k);
        model.erase(k);
        CHECK(!f.contains(k));
    }
    walk(f);
}

template<class K, class V, class C = std::less<K>>
void maps(std::uint64_t seed, std::uint64_t range, int steps = 200000) {
    vibes::fastbuffermap<K, V, C> f;
    std::map<K, V, C> model;
    std::mt19937_64 rng(seed);
    const auto walk = [&](const auto& s) {
        auto m = model.begin();
        s.for_each([&](const K& k, const V& v) { CHECK(m != model.end() && k == m->first && alike(v, m->second)); ++m; });
        CHECK(m == model.end() && s.size() == model.size());
        check_tree(s);
    };
    for (int step = 0; step < steps; ++step) {
        const unsigned adding = step / (steps / 8 + 1) % 2 == 0 ? 60 : 30;
        const unsigned op = static_cast<unsigned>(rng() % 100);
        const K k = any_key<K>(rng, range);
        const std::uint64_t r = rng();
        if (op < adding) f.only_insert(k, make_value<V>(r)), model.try_emplace(k, make_value<V>(r));
        else if (op < 85) f.only_erase(k), model.erase(k);
        else if (op < 97) CHECK(f.contains(k) == (model.count(k) != 0));
        else switch (rng() % 64) {
        case 0: CHECK(f.try_emplace(k, make_value<V>(r)) == model.try_emplace(k, make_value<V>(r)).second); break;
        case 1: CHECK(f.insert_or_assign(k, make_value<V>(r)) == model.insert_or_assign(k, make_value<V>(r)).second); break;
        case 2: CHECK(f.erase(k) == (model.erase(k) != 0)); break;
        case 3: {
            const auto m = model.find(k);
            const auto v = f.find(k);
            CHECK(bool(v) == (m != model.end()) && (!v || alike(*v, m->second)));
            break;
        }
        case 4: f[k] = make_value<V>(r), model[k] = make_value<V>(r); break;
        case 5: if (model.count(k)) CHECK(alike(f.at(k), model.at(k))); break;
        case 6: if constexpr (std::is_copy_constructible_v<V>) {
            const auto copy = f;
            walk(copy);
        } break;
        case 7: {
            auto taken = std::move(f);
            f.only_insert(k, make_value<V>(r));
            f = std::move(taken);
            break;
        }
        case 8: if (rng() % 8 == 0) f.clear(), model.clear(); break;
        case 9: {
            const auto m = model.lower_bound(k);
            const auto e = f.lower_bound(k);
            CHECK(e ? m != model.end() && *e.key == m->first && alike(*e.value, m->second) : m == model.end());
            break;
        }
        default: break;
        }
        if (step % 9973 == 0) walk(f);
    }
    walk(f);
    for (int i = 0; i < 10; ++i) f.only_insert(any_key<K>(rng, range), make_value<V>(1)); // These go down with the map.
}

// Memory that can run out.
struct limited {
    static inline long left = -1; // Allocations that still succeed. Below 0 there is no limit.
    static bool take() { return left < 0 || left-- > 0; }
};
template<class T>
struct limited_allocator {
    using value_type = T;
    limited_allocator() = default;
    template<class U> limited_allocator(const limited_allocator<U>&) {}
    T* allocate(std::size_t n) {
        if (!limited::take()) {
            limited::left = 0;
            throw std::bad_alloc();
        }
        return std::allocator<T>().allocate(n);
    }
    void deallocate(T* p, std::size_t n) { std::allocator<T>().deallocate(p, n); }
    friend bool operator==(const limited_allocator&, const limited_allocator&) { return true; }
};
// A call that throws loses its own change and no other.
void out_of_memory() {
    std::mt19937_64 rng(5);
    for (int round = 0; round < 200; ++round) {
        vibes::fastbufferset<int, std::less<int>, limited_allocator<int>> f;
        std::set<int> model;
        int thrown = 0;
        limited::left = static_cast<long>(rng() % 12);
        for (int i = 0; i < 3000; ++i) {
            const int k = static_cast<int>(rng() % 4000);
            const bool adds = rng() % 4 != 0;
            try {
                if (adds) f.only_insert(k);
                else f.only_erase(k);
                if (adds) model.insert(k);
                else model.erase(k);
            } catch (const std::bad_alloc&) {
                ++thrown;
                if (thrown == 1) for (int j = 0; j < 4000; ++j) CHECK(f.contains(j) == (model.count(j) != 0));
                if (thrown == 3) limited::left = -1;
            }
        }
        limited::left = -1;
        CHECK(f.size() == model.size());
        check_tree(f);
        auto m = model.begin();
        f.for_each([&](int k) { CHECK(k == *m); ++m; });
    }
}

void small_things() {
    vibes::fastbufferset<int> s{3, 1, 2, 3};
    CHECK(s.size() == 3 && s.contains(2));
    for (int i = 0; i < 1000; ++i) s.only_insert(i);
    for (int i = 0; i < 200; ++i) s.only_insert(*s.find(i)); // The key lies in the tree that the call changes.
    CHECK(s.size() == 1000);
    vibes::fastbufferset<int> t;
    CHECK(!(s == t));
    t = s;
    CHECK(s == t);
    t = std::as_const(t);
    CHECK(t.size() == 1000);

    vibes::fastbuffermap<int, std::string> m{{1, "one"}, {2, "two"}};
    m.only_insert(1, "other");
    CHECK(m.at(1) == "one" && m.size() == 2);
    m.only_erase(1);
    m.only_insert(1, 3, 'x');
    CHECK(m.at(1) == "xxx");
    for (int i = 0; i < 100; ++i) m.only_insert(i + 10, *m.find(1)); // So does the value.
    CHECK(m.at(109) == "xxx" && m.size() == 102);

#if VIBES_BMINUS_AVX512
    // The buffer is a compile-time choice, and the other types know nothing of it.
    static_assert(sizeof(unsorted_set<int>) == sizeof(vibes::fastfastset<int>));
    static_assert(sizeof(vibes::fastbufferset<int>) > sizeof(unsorted_set<int>));
#endif
#if !defined(_MSC_VER) || defined(__clang__) // MSVC ignores [[no_unique_address]].
    static_assert(sizeof(vibes::fastbufferset<std::string>) == sizeof(unsorted_set<std::string>));
#endif
    static_assert(std::is_nothrow_move_constructible_v<vibes::fastbufferset<int>>);
}

// Changes that wait remember their leaf. Here the container becomes empty meanwhile and
// gives all leaves back, and then stays small or gets new ones.
void leaves_that_are_gone() {
    for (int n : {40, 100, 400, 20000}) for (int more : {0, 60, 300}) {
        vibes::fastbufferset<int> s;
        std::set<int> model;
        const auto now = [&](int k) { CHECK(s.insert(k) == model.insert(k).second); };
        const auto later = [&](int k) { s.only_insert(k), model.insert(k); };
        for (int i = 0; i < n; ++i) now(4 * i);
        for (int i = 1; i < 7; ++i) later(4 * (n - i) - 2);
        s.only_erase(4 * n - 4), model.erase(4 * n - 4);
        for (int i = 0; i < n; ++i) CHECK(s.erase(4 * i) == (model.erase(4 * i) != 0));
        for (int i = 0; i < more; ++i) now(4 * i + 1);
        for (int i = 0; i < 40; ++i) later(1000000 + i);
        auto m = model.begin();
        s.for_each([&](int k) { CHECK(m != model.end() && k == *m); ++m; });
        CHECK(m == model.end());
        check_tree(s);
    }
}

// Reads from several threads are fine after sort_leaves().
void threads() {
    vibes::fastbufferset<int> s;
    std::mt19937 rng(1);
    for (int i = 0; i < 50000; ++i) s.only_insert(static_cast<int>(rng() % 100000));
    s.sort_leaves();
    std::vector<std::thread> readers;
    for (int t = 0; t < 4; ++t) readers.emplace_back([&s, t] {
        std::size_t n = 0;
        s.for_each([&](int k) { CHECK(s.contains(k)); ++n; });
        CHECK(n == s.size() && *s.first() <= *s.lower_bound(1000 * t));
    });
    for (auto& t : readers) t.join();
}

} // namespace

int main() {
    if constexpr (in_part(0)) {
        for (std::uint64_t range : {20, 300, 50000}) {
            sets<std::int32_t>(1, range);
            sets<std::uint32_t, std::greater<>>(2, range);
            sets<float>(3, range);
        }
    }
    if constexpr (in_part(1)) {
        for (std::uint64_t range : {20, 300, 50000}) {
            sets<std::int64_t>(4, range);
            sets<std::uint64_t, std::greater<std::uint64_t>>(5, range);
            sets<double, std::greater<>>(6, range);
        }
        sets<std::string>(7, 5000, 100000); // Nothing waits here.
        sets<short>(8, 5000);
    }
    if constexpr (in_part(2)) {
        for (std::uint64_t range : {30, 20000}) {
            maps<std::int32_t, std::int32_t>(9, range);
            maps<std::int32_t, std::uint64_t, std::greater<>>(10, range);
            maps<std::uint64_t, char>(11, range);
            maps<std::uint32_t, std::string>(12, range);
        }
    }
    if constexpr (in_part(3)) {
        for (std::uint64_t range : {30, 20000}) {
            maps<std::int64_t, std::unique_ptr<int>>(13, range);
            maps<double, std::string>(14, range);
        }
        maps<std::string, std::string>(15, 5000, 60000);
        out_of_memory();
        small_things();
        leaves_that_are_gone();
        found_keys_as_arguments<vibes::fastbufferset<std::uint32_t>>(1);
        found_keys_as_arguments<vibes::fastbufferset<std::int64_t>>(2);
        found_keys_as_arguments<vibes::fastbufferset<double, std::greater<>>>(3);
        found_values_as_arguments<vibes::fastbuffermap>();
        threads();
    }
}
