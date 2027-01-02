// Copies and assignments of small tables, which take over where the elements of the other table are.
#include "inspect.hpp"

#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <map>
#include <memory>
#include <new>
#include <random>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

#ifndef VIBES_TEST_PART
#define VIBES_TEST_PART 0
#endif

// Memory can run out, and nothing may be left over.
long allocations_left = -1, in_use = 0; // -1 for no limit.
static void* get(std::size_t n) {
    if (allocations_left == 0) throw std::bad_alloc();
    if (allocations_left > 0) --allocations_left;
    void* const p = std::malloc(n ? n : 1);
    if (!p) throw std::bad_alloc();
    ++in_use;
    return p;
}
static void give(void* p) noexcept { if (p) --in_use, std::free(p); }
void* operator new(std::size_t n) { return get(n); }
void* operator new[](std::size_t n) { return get(n); }
void operator delete(void* p) noexcept { give(p); }
void operator delete[](void* p) noexcept { give(p); }
void operator delete(void* p, std::size_t) noexcept { give(p); }
void operator delete[](void* p, std::size_t) noexcept { give(p); }

using vibes::detail::hashing::inspect;
std::mt19937 rng(17);
std::size_t below(std::size_t n) { return rng() % n; }

// A hash that sends most keys to the same places.
struct crowded {
    template<class T> std::size_t operator()(const T& k) const noexcept { return std::hash<T>()(k) % 3; }
};
struct of_pair {
    std::size_t operator()(const std::pair<int, int>& p) const noexcept { return static_cast<std::size_t>(p.first) * 0x9e3779b97f4a7c15u + static_cast<std::size_t>(p.second); }
};
struct of_vector {
    std::size_t operator()(const std::vector<int>& v) const noexcept { return v.empty() ? 0 : static_cast<std::size_t>(v[0]) * 0x9e3779b97f4a7c15u; }
};
struct own { // Runs code of its own when it is copied, and can fail at that.
    int value = 0;
    std::unique_ptr<int> memory;
    explicit own(int v) : value(v), memory(std::make_unique<int>(v)) {}
    own(const own& o) : own(o.value) {}
    own(own&& o) = default;
    own& operator=(const own&) = delete;
    friend bool operator==(const own& a, const own& b) { return a.value == b.value; }
};
struct of_own {
    std::size_t operator()(const own& o) const noexcept { return std::hash<int>()(o.value); }
};

template<class K> K make(int i) {
    if constexpr (std::is_same_v<K, std::string>) return i % 3 ? std::to_string(i) : "a string with memory of its own " + std::to_string(i);
    else if constexpr (std::is_same_v<K, std::vector<int>>) return K(static_cast<std::size_t>(i % 5) + 1, i);
    else if constexpr (std::is_same_v<K, std::pair<int, int>>) return {i, -i};
    else return K(i);
}
template<class C> void add(C& c, int i) {
    using K = typename C::key_type;
    if constexpr (requires { typename C::mapped_type; }) c.emplace(make<K>(i), make<typename C::mapped_type>(i + 1));
    else c.insert(make<K>(i));
}
// About n elements, with gaps where others were.
template<class C> C some(std::size_t n) {
    using K = typename C::key_type;
    C c;
    if (below(4) == 0) c.reserve(below(200));
    const std::size_t more = below(3) ? 0 : below(100);
    const int range = 40 + static_cast<int>(3 * (n + more));
    while (c.size() < n + more) add(c, static_cast<int>(below(static_cast<std::size_t>(range))));
    if (below(2)) while (c.size() > n) c.erase(c.begin());
    else for (int i = 0; c.size() > n; ++i) c.erase(make<K>(i));
    return c;
}
template<class C> void same(const C& a, const C& b) {
    inspect::check(a);
    inspect::check(b);
    CHECK(a.size() == b.size() && a == b);
    for (const auto& v : a) {
        const typename C::key_type* k;
        if constexpr (requires { typename C::mapped_type; }) k = &v.first; else k = &v;
        const auto at = b.find(*k);
        CHECK(at != b.end() && *at == v && std::addressof(*at) != std::addressof(v));
    }
    CHECK(std::equal(a.begin(), a.end(), b.begin(), b.end())); // In the same order.
}
template<class C> void change(C& c) {
    using K = typename C::key_type;
    std::map<int, bool> now;
    for (int i = 0; i < 60; ++i) {
        const int k = static_cast<int>(below(300));
        if (below(2)) add(c, k), now[k] = true;
        else c.erase(make<K>(k)), now[k] = false;
    }
    for (const auto& [k, here] : now) CHECK(c.contains(make<K>(k)) == here);
    inspect::check(c);
}

template<class C> void copies() {
    const long before = in_use;
    for (int round = 0; round < 1500; ++round) {
        const auto size = [&] { return below(3) ? below(12) : below(round % 8 ? 150 : 700); };
        C a = some<C>(size());
        const C first = a;
        same(a, first);
        C b = some<C>(below(2) ? a.size() : size());
        b = a;
        same(a, b);
        b = *std::addressof(b);
        same(a, b);
        b = first; // Now with memory that fits.
        same(a, b);
        change(b);
        change(a);
        b = a;
        same(a, b);
        a.clear();
        inspect::check(a);
        {
            const long now = in_use;
            const C none(a);
            CHECK(none.empty() && in_use == now); // An empty copy needs no memory.
        }
        b = a;
        CHECK(b.empty());
        change(b);
        C c = first;
        change(c);
    }
    for (std::size_t n : {4000, 5000, 9000}) { // Many blocks, some with gaps.
        const C a = some<C>(n);
        const C b(a);
        same(a, b);
        C c = some<C>(n / 2);
        c = a;
        same(a, c);
        change(c);
    }
    // Each time one more allocation works, until the whole copy does.
    for (std::size_t n : {1, 2, 4, 5, 13, 40, 64, 65, 100, 300}) for (int round = 0; round < 12; ++round) {
        const C a = some<C>(n);
        for (long limit = 0;; ++limit) {
            C b = some<C>(round % 3 ? below(20) : n);
            bool done = true;
            allocations_left = limit;
            try {
                if (round & 1) b = a;
                else { C c(a); allocations_left = -1; b.swap(c); }
            } catch (const std::bad_alloc&) { done = false; }
            allocations_left = -1;
            inspect::check(b);
            if (done) same(a, b);
            change(b);
            if (done) break;
        }
        inspect::check(a);
    }
    CHECK(in_use == before);
}

// Elements that refer to something else are made again and not assigned.
void references() {
    using pair = std::pair<int&, int>;
    struct hash { std::size_t operator()(const pair& p) const noexcept { return static_cast<std::size_t>(p.second); } };
    struct equal { bool operator()(const pair& a, const pair& b) const noexcept { return a.second == b.second; } };
    int x[8] = {0, 1, 2, 3, 4, 5, 6, 7};
    vibes::unordered_set<pair, hash, equal> a, b;
    for (int i = 0; i < 4; ++i) a.emplace(x[i], i), b.emplace(x[i + 4], i);
    b = a;
    inspect::check(b);
    for (int i = 0; i < 8; ++i) CHECK(x[i] == i);
    for (int i = 0; i < 4; ++i) CHECK(&b.find(pair(x[7], i))->first == &x[i]);
}

// Copying must keep iteration order even if the two arenas have
// different numbers of blocks or holes in different places.
template<class C> void reuse_blocks() {
    if constexpr (vibes::detail::nodes::always) return;
    const auto put = [](C& c, int i) {
        if constexpr (std::is_same_v<typename C::key_type, std::string>) {
            if constexpr (requires { typename C::mapped_type; }) c.emplace(std::to_string(i), i);
            else c.emplace(std::to_string(i));
        }
        else add(c, i);
    };
    for (int n : {65, 66, 96, 128, 160}) {
        C a, b;
        for (int i = 0; i != n; ++i) put(a, i), put(b, i + 200);
        allocations_left = 0;
        b = a;
        b = a;
        allocations_left = -1;
        same(a, b);
        put(b, 1000);
        inspect::check(b);
    }
    for (int n = 1; n <= 32; ++n) for (int extra : {0, 3, 10}) {
        C a, b;
        for (int i = 0; i != n + extra; ++i) put(a, i), put(b, i + 100);
        for (int i = 0; i != extra; ++i) {
            a.erase(a.begin());
            b.erase(std::next(b.begin(), 1));
        }
        auto assign = [&] {
            allocations_left = 0;
            b = a;
            allocations_left = -1;
            same(a, b);
        };
        assign();
        a.reserve(static_cast<std::size_t>(n + 10));
        assign();
        b.reserve(static_cast<std::size_t>(n + 7));
        assign();
        put(b, 1000);
        CHECK(b.size() == a.size() + 1);
        inspect::check(b);
    }
}

// Shrinking the index can leave just one value per element block.
void sparse_assignment() {
    if constexpr (vibes::detail::nodes::always) return;
    vibes::unordered_map<int, std::string> a, b;
    constexpr int n = 32;
    for (int i = 0; i != n; ++i) a.emplace(i, "a");
    const auto filled = in_use;
    for (int i = 0; i != n * 64; ++i) b.emplace(i, "b");
    for (int i = 0; i != n * 64; ++i) if (i % 64) b.erase(i);
    b.rehash(0);
    allocations_left = 0;
    b = a;
    allocations_left = -1;
    CHECK(in_use <= filled + 2); // The index and a single block.
    same(a, b);
    b.emplace(100, "c");
    inspect::check(b);
}

// Exercise a throwing construction in each block, including its first slot.
void failed_assignment() {
    using C = vibes::unordered_map<int, std::string>;
    const long before = in_use;
    for (int n : {32, 101}) for (int extra : {0, 3}) for (int limit = 0; limit != n; ++limit) {
        C a, b;
        for (int i = 0; i != n + extra; ++i) {
            a.emplace(i, std::string(80, 'a'));
            b.emplace(n + i, std::string(80, 'b'));
        }
        for (int i = 0; i != extra; ++i) a.erase(i), b.erase(n + 7 + i);
        allocations_left = limit;
        try { b = a; CHECK(false); } catch (const std::bad_alloc&) {}
        allocations_left = -1;
        inspect::check(b);
        b = a;
        same(a, b);
    }
    constexpr int n = 32;
    for (int limit = 0; limit != n; ++limit) {
        C a, b;
        for (int i = 0; i != n; ++i) a.emplace(i, std::string(110, 'a'));
        for (int i = 0; i != n * 64; ++i) b.emplace(i, "b");
        for (int i = 0; i != n * 64; ++i) if (i % 64) b.erase(i);
        b.rehash(0);
        allocations_left = limit;
        try { b = a; CHECK(false); } catch (const std::bad_alloc&) {}
        allocations_left = -1;
        inspect::check(b);
        b = a;
        same(a, b);
    }
    CHECK(in_use == before);
}

// Allocators that aren't equal, and go along with an assignment or don't.
struct alignas(16) owner { int id; }; // In front of the memory. std::max_align_t has only 8 bytes with MSVC.
template<class T, bool Goes>
struct numbered {
    using value_type = T;
    using propagate_on_container_copy_assignment = std::bool_constant<Goes>;
    template<class U> struct rebind { using other = numbered<U, Goes>; };
    int id;
    explicit numbered(int i) noexcept : id(i) {}
    template<class U> numbered(const numbered<U, Goes>& o) noexcept : id(o.id) {}
    T* allocate(std::size_t n) {
        static_assert(alignof(T) <= sizeof(owner) && sizeof(owner) == 16);
        auto* const p = static_cast<owner*>(::operator new(n * sizeof(T) + sizeof(owner)));
        p->id = id;
        return reinterpret_cast<T*>(p + 1);
    }
    void deallocate(T* p, std::size_t) noexcept {
        auto* const start = reinterpret_cast<owner*>(p) - 1;
        CHECK(start->id == id);
        ::operator delete(start);
    }
    friend bool operator==(const numbered&, const numbered&) = default;
};
template<bool Goes> void allocators() {
    const long before = in_use;
    using C = vibes::unordered_set<int, std::hash<int>, std::equal_to<int>, numbered<int, Goes>>;
    for (int round = 0; round < 400; ++round) {
        C a(numbered<int, Goes>(1)), b(numbered<int, Goes>(static_cast<int>(below(2)) + 1));
        for (std::size_t i = below(80); i; --i) a.insert(static_cast<int>(below(200)));
        for (std::size_t i = below(80); i; --i) b.insert(static_cast<int>(below(200)));
        const int id = b.get_allocator().id;
        b = a;
        CHECK(b.get_allocator().id == (Goes ? 1 : id));
        same(a, b);
        const C c(a);
        same(a, c);
        change(b);
    }
    CHECK(in_use == before);
}

int main() {
#if VIBES_TEST_PART == 0
    copies<vibes::unordered_set<int>>();
    copies<vibes::unordered_map<long long, int>>();
    copies<vibes::unordered_set<int, crowded>>();
    references();
    reuse_blocks<vibes::unordered_set<int>>();
    reuse_blocks<vibes::unordered_map<int, int>>();
    reuse_blocks<vibes::unordered_map<long long, int>>();
    reuse_blocks<vibes::unordered_set<long long>>();
#elif VIBES_TEST_PART == 1
    using str = std::string;
    reuse_blocks<vibes::unordered_map<str, int>>();
    reuse_blocks<vibes::unordered_set<str>>();
    sparse_assignment();
    failed_assignment();
    copies<vibes::unordered_set<str>>();
    copies<vibes::unordered_map<str, str>>();
    copies<vibes::unordered_set<str, crowded>>();
#else
    copies<vibes::unordered_set<std::pair<int, int>, of_pair>>();
    copies<vibes::unordered_set<std::vector<int>, of_vector>>();
    copies<vibes::unordered_set<own, of_own>>();
    allocators<false>();
    allocators<true>();
#endif
    std::puts("ok");
}
