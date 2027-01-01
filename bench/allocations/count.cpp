// How many heap allocations and bytes small sets and maps take, beside std. Exact, no timing.
//
//     g++ -std=c++20 -O2 -march=x86-64-v3 -Iinclude bench/allocations/count.cpp -o count && ./count
//
// Prints CSV. "fill" adds random keys one at a time to a new container. "copy" is the copy
// constructor, "assign" gives a container of as many other keys the contents of another one,
// "change" erases one key and adds another, 100 times. calls is the number of allocations,
// live the bytes that the container still holds after it, both with glibc's rounding and its
// 8 bytes for each block. The numbers are for one container.
#include <cstdio>
#include <cstdlib>
#include <malloc.h>
#include <map>
#include <new>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include <vibes/fast_unordered.hpp>
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <vibes/unordered.hpp>
#ifdef EXTRA // Another header with types to count, and EXTRA_TYPES with calls of count_all.
#include EXTRA
#endif

static long calls, live;
static void* taken(void* p) { if (!p) throw std::bad_alloc(); ++calls; live += static_cast<long>(malloc_usable_size(p)) + 8; return p; }
void* operator new(std::size_t n) { return taken(std::malloc(n)); }
void* operator new(std::size_t n, std::align_val_t a) { const auto k = static_cast<std::size_t>(a); return taken(std::aligned_alloc(k, (n + k - 1) / k * k)); }
void operator delete(void* p) noexcept { if (p) live -= static_cast<long>(malloc_usable_size(p)) + 8; std::free(p); }
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
void operator delete(void* p, std::align_val_t) noexcept { operator delete(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { operator delete(p); }

template<class K> K key(unsigned x) {
    if constexpr (std::is_same_v<K, std::string>) return "key " + std::to_string(x % 1000000); // Fits into the string object.
    else return static_cast<K>(x);
}
template<class C, class K> void add(C& c, const K& k) {
    if constexpr (requires { typename C::mapped_type; }) c[k] = {};
    else c.insert(k);
}

template<class C>
void count_all(const char* name) {
    using K = typename C::key_type;
    for (const std::size_t n : {1, 2, 3, 4, 8, 16, 32}) {
        std::mt19937 random(7);
        const auto fill = [&](C& c) { while (c.size() < n) add(c, key<K>(random())); };
        const auto print = [&](const char* what, const C& container, long before) {
            // GCC can otherwise report zero allocations for a one-key unordered copy.
            asm volatile("" : : "g"(&container) : "memory");
            std::printf("%s,%zu,%zu,%s,%ld,%ld\n", name, sizeof(C), n, what, calls, live - before);
        };
        const long none = live;
        { calls = 0; C a; fill(a); print("fill", a, none); }
        C a, b;
        fill(a);
        fill(b);
        { const long before = live; calls = 0; C c(a); print("copy", c, before); }
        { const long before = live; calls = 0; b = a; print("assign", b, before); }
        std::vector<K> old, fresh;
        for (int i = 0; i < 100; ++i) fresh.push_back(key<K>(random()));
        for (const auto& x : a) {
            if constexpr (requires { x.first; }) old.push_back(x.first);
            else old.push_back(x);
        }
        for (const auto& k : fresh) old.push_back(k);
        const long before = live;
        calls = 0;
        for (std::size_t i = 0; i < 100; ++i) { a.erase(old[i]); add(a, fresh[i]); }
        print("change", a, before);
    }
}

int main() {
    std::puts("type,object,n,what,calls,live");
    count_all<std::set<int>>("std::set<int>");
    count_all<vibes::set<int>>("vibes::set<int>");
    count_all<vibes::fastset<int>>("vibes::fastset<int>");
    count_all<std::map<int, int>>("std::map<int;int>");
    count_all<vibes::map<int, int>>("vibes::map<int;int>");
    count_all<vibes::fastmap<int, int>>("vibes::fastmap<int;int>");
    count_all<std::map<std::string, int>>("std::map<string;int>");
    count_all<vibes::map<std::string, int>>("vibes::map<string;int>");
    count_all<vibes::fastmap<std::string, int>>("vibes::fastmap<string;int>");
    count_all<std::unordered_set<int>>("std::unordered_set<int>");
    count_all<vibes::unordered_set<int>>("vibes::unordered_set<int>");
    count_all<vibes::fast_unordered_set<int>>("vibes::fast_unordered_set<int>");
    count_all<std::unordered_map<int, int>>("std::unordered_map<int;int>");
    count_all<vibes::unordered_map<int, int>>("vibes::unordered_map<int;int>");
    count_all<vibes::fast_unordered_map<int, int>>("vibes::fast_unordered_map<int;int>");
    count_all<std::unordered_map<std::string, int>>("std::unordered_map<string;int>");
    count_all<vibes::unordered_map<std::string, int>>("vibes::unordered_map<string;int>");
    count_all<vibes::fast_unordered_map<std::string, int>>("vibes::fast_unordered_map<string;int>");
#ifdef EXTRA_TYPES
    EXTRA_TYPES
#endif
}
