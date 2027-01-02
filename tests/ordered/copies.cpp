// Copies and assignments of sets and maps with a tree, which take over the memory and the leaves that are there.
#include "inspect.hpp"

#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include <cstddef>
#include <cstdlib>
#include <functional>
#include <map>
#include <new>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

#ifndef VIBES_TEST_PART
#define VIBES_TEST_PART 0
#endif

// Memory can run out, and nothing may be left over.
long allocations_left = -1, in_use = 0; // -1 for no limit.
std::size_t bytes = 0;
constexpr std::size_t front = 2 * alignof(std::max_align_t); // Keeps the size.
static void* get(std::size_t n) {
    if (allocations_left == 0) throw std::bad_alloc();
    if (allocations_left > 0) --allocations_left;
    void* const p = std::malloc(front + n);
    if (!p) throw std::bad_alloc();
    ++in_use;
    bytes += *::new (p) std::size_t(n);
    return static_cast<char*>(p) + front;
}
static void give(void* p) noexcept {
    if (!p) return;
    void* const start = static_cast<char*>(p) - front;
    --in_use;
    bytes -= *static_cast<std::size_t*>(start);
    std::free(start);
}
void* operator new(std::size_t n) { return get(n); }
void* operator new[](std::size_t n) { return get(n); }
void operator delete(void* p) noexcept { give(p); }
void operator delete[](void* p) noexcept { give(p); }
void operator delete(void* p, std::size_t) noexcept { give(p); }
void operator delete[](void* p, std::size_t) noexcept { give(p); }

std::mt19937 rng(23);
int below(std::size_t n) { return static_cast<int>(rng() % n); }

template<class T> struct make { static T from(int i) { return T(i); } };
template<> struct make<std::string> { // Some have memory, and many start alike.
    static std::string from(int i) { return i % 3 ? std::to_string(i) : "the same start " + std::to_string(i); }
};
template<> struct make<std::vector<int>> { static std::vector<int> from(int i) { return std::vector<int>(static_cast<std::size_t>(i % 5 + 1), i); } };
template<class A, class B> struct make<std::pair<A, B>> { static std::pair<A, B> from(int i) { return {make<std::remove_const_t<A>>::from(i), make<B>::from(i / 2)}; } };

template<class C> const typename C::key_type& key_of(const typename C::value_type& v) {
    if constexpr (requires { typename C::mapped_type; }) return v.first; else return v;
}
template<class C, class S> void check(const C& c, const S& s) {
    check_tree(c);
    CHECK(c.size() == s.size() && std::equal(c.begin(), c.end(), s.begin(), s.end()));
    CHECK(std::equal(c.rbegin(), c.rend(), s.rbegin(), s.rend()));
}

// C beside S, which is what std makes of the same steps.
template<class C, class S>
struct both {
    C c;
    S s;
    void add(int i) {
        const auto v = make<typename C::value_type>::from(i);
        c.insert(v);
        s.insert(v);
    }
    void drop(int i) {
        const auto v = make<typename C::value_type>::from(i);
        CHECK(c.erase(key_of<C>(v)) == s.erase(key_of<C>(v)));
    }
    static both some(int n) { // Filled in order or not, sometimes with more that is erased again.
        both b;
        const int how = below(4), start = below(1000);
        for (int i = 0; i < n; ++i) b.add(how & 1 ? start + i : below(static_cast<std::size_t>(4 * n)));
        if (how & 2) {
            for (int i = 0; i < 2 * n; ++i) b.add(100000 + i);
            for (int i = 0; i < 2 * n; ++i) b.drop(100000 + (i * 7) % (2 * n));
        }
        return b;
    }
    void change(int times) {
        while (times--) {
            const int i = below(5000);
            if (below(2)) add(i);
            else drop(i);
        }
    }
    void check() const { ::check(c, s); }
};

int some_size() {
    static constexpr int sizes[] = {0, 1, 7, 48, 49, 61, 62, 63, 93, 94, 200, 960, 961, 962, 992, 993, 2000, 3000};
    return below(8) ? sizes[static_cast<std::size_t>(below(std::size(sizes)))] : below(3000);
}

template<class C, class S>
void random_steps(int rounds) {
    using pair = both<C, S>;
    std::vector<pair> all;
    for (int i = 0; i < 4; ++i) all.push_back(pair::some(some_size()));
    for (int r = 0; r < rounds; ++r) {
        auto &a = all[static_cast<std::size_t>(below(4))], &b = all[static_cast<std::size_t>(below(4))];
        switch (below(6)) {
        case 0: a = pair::some(some_size()); break;
        case 1: a.change(below(200)); break;
        case 2: {
            pair copy = b;
            copy.check();
            copy.change(50);
            copy.check();
            std::swap(a, copy);
            break;
        }
        default:
            a = b;
            a.check();
            if (below(2)) a.change(below(3) ? 20 : 500);
        }
        a.check();
        b.check();
    }
}

// Large ones have more levels, and elements far apart are not used again.
template<class C, class S>
void large() {
    auto a = both<C, S>::some(35000), b = both<C, S>::some(31 * 31 * 31 + 1);
    for (int i = 0; i < 3; ++i) {
        a = b;
        a.check();
        a.change(300);
        a.check();
        std::swap(a, b);
    }
    const auto c = a;
    c.check();
    a = both<C, S>::some(100);
    a.check();
    a = c;
    a.check();
}

// Every allocation of an assignment or a copy fails once.
template<class C, class S>
void without_memory(int from, int to) {
    const auto b = both<C, S>::some(from);
    for (long limit = 0;; limit = limit < 40 ? limit + 1 : limit + limit / 3) {
        const long before = in_use;
        bool failed = false;
        {
            auto a = both<C, S>::some(to);
            allocations_left = limit;
            try { a.c = b.c; } catch (const std::bad_alloc&) { failed = true; }
            allocations_left = -1;
            check_tree(a.c);
            CHECK(static_cast<std::size_t>(std::distance(a.c.begin(), a.c.end())) == a.c.size());
            if (!failed) check(a.c, b.s);
            a.c = b.c; // Still good to use.
            check(a.c, b.s);
        }
        CHECK(in_use == before);
        allocations_left = limit;
        try { const C c = b.c; allocations_left = -1; check(c, b.s); } catch (const std::bad_alloc&) { failed = true; }
        allocations_left = -1;
        CHECK(in_use == before);
        b.check();
        if (!failed) return;
    }
}

template<class C, class S>
void all(int rounds) {
    random_steps<C, S>(rounds);
    without_memory<C, S>(700, 500);
    without_memory<C, S>(70, 500);
    without_memory<C, S>(1000, 60);
}
template<class K, class Compare = std::less<K>>
void sets(int rounds) {
    all<vibes::set<K, Compare>, std::set<K, Compare>>(rounds);
    all<vibes::multiset<K, Compare>, std::multiset<K, Compare>>(rounds);
}
template<class K, class M>
void maps(int rounds) {
    all<vibes::map<K, M>, std::map<K, M>>(rounds);
    all<vibes::multimap<K, M>, std::multimap<K, M>>(rounds);
}

// Neither copies nor assignments make a container keep far more memory than it needs.
void memory() {
    vibes::set<int> large, few;
    for (int i = 0; i < 20000; ++i) large.insert(i * 7919 % 20000);
    for (int i = 0; i < 100; ++i) few.insert(i);
    const long before = in_use;
    auto a = large;
    const long blocks = in_use - before + 4;
    for (int i = 0; i < 100; ++i) a = large;
    CHECK(in_use - before <= blocks);
    a = few;
    check_tree(a);
    for (int i = 0; i < 100; ++i) a = i & 1 ? few : large;
    CHECK(a == few && in_use - before <= blocks);
}
template<class T>
void memory_after(std::size_t n) {
    vibes::set<T> source;
    for (std::size_t i = 0; i < n; ++i) source.insert(make<T>::from(static_cast<int>(i * 7919 % n)));
    const std::size_t start = bytes;
    const auto copy = source;
    const std::size_t fresh = bytes - start;
    for (const std::size_t past : {n, 2 * n, 30 * n}) for (const bool shrunk : {false, true}) {
        const std::size_t before = bytes;
        vibes::set<T> a;
        for (std::size_t i = 0; i < past; ++i) a.insert(make<T>::from(static_cast<int>(i)));
        if (shrunk) while (a.size() > n / 2) a.erase(a.begin());
        a = source;
        check_tree(a);
        CHECK(a == source && bytes - before <= 2 * fresh);
        a.clear();
        CHECK(bytes == before);
    }
}

// A container that had long texts gives back their memory when it is assigned short ones.
template<class C>
void long_texts() {
    for (int n : {1, 3, 20, 100, 1000}) for (int longer : {20, 300, 5000}) {
        C texts, shorter;
        for (int i = 0; i < n; ++i) {
            texts.insert(std::string(static_cast<std::size_t>(longer), 'x') + std::to_string(i));
            shorter.insert(std::to_string(i));
        }
        texts = shorter;
        check(texts, shorter);
        CHECK(texts == shorter);
        for (const std::string& s : texts) CHECK(s.capacity() <= 2 * s.size() + 64);
    }
}

// Each string copy needs its own buffer. Every failure should leave
// just the successfully copied prefix and enough space for another try.
void pinned_slots() {
    const auto before = in_use;
    for (int n : {1, 2, 3, 5, 8, 15, 21, 32, 47, 48}) {
        for (int extra : {-1, 0, 1}) {
            if (n + extra < 1 || n + extra > 48) continue;
            for (int at = 0; at < n; ++at) {
                vibes::map<int, std::string> a, b;
                for (int i = 0; i != n; ++i) a.emplace(i, std::string(100, char('a' + i % 20)));
                for (int i = n + extra; i; --i) b.emplace(i + 100, std::string(80, 'z'));
                allocations_left = at;
                try { b = a; CHECK(false); } catch (const std::bad_alloc&) {}
                allocations_left = -1;
                check_tree(b);
                auto next = a.begin();
                for (const auto& v : b) {
                    CHECK(next != a.end() && *next == v);
                    ++next;
                }
                b = a;
                CHECK(b == a);
                check_tree(b);
                b.erase(b.begin());
                b.emplace(-1, "new");
                check_tree(b);
            }
        }
    }
    CHECK(in_use == before);
}

int main() {
    const int rounds = sanitized ? 120 : 400;
#if VIBES_TEST_PART == 0
    sets<int>(rounds);
    sets<long long, std::greater<>>(rounds);
    sets<double>(rounds);
    large<vibes::set<int>, std::set<int>>();
    memory();
    memory_after<int>(100);
    memory_after<int>(4000);
#elif VIBES_TEST_PART == 1
    sets<std::string>(rounds);
    sets<std::vector<int>>(rounds);
    large<vibes::set<std::string>, std::set<std::string>>();
    memory_after<std::string>(100);
    memory_after<std::string>(1000);
    long_texts<vibes::set<std::string>>();
    long_texts<vibes::multiset<std::string>>();
#else
    sets<std::pair<int, int>>(rounds);
    pinned_slots();
    maps<int, std::string>(rounds);
    maps<std::string, int>(rounds);
    maps<int, int>(rounds);
    large<vibes::map<int, std::string>, std::map<int, std::string>>();
#endif
    std::puts("ok");
}
