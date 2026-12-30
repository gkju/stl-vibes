// extract, insert(node) and merge, next to std's containers. Elements keep their addresses,
// handles outlive containers, and iterators held across a merge stay valid.
#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include "../faults.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <memory_resource>
#include <random>
#include <set>
#include <string>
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

// Neither movable nor quiet, so the containers can't take shortcuts.
struct heavy {
    int* p;
    heavy(int v) : p(new int(v)) {}
    heavy(const heavy& o) : p(new int(*o.p)) {}
    heavy& operator=(const heavy& o) { *p = *o.p; return *this; } // libc++'s copies of a set need it.
    ~heavy() { delete p; }
    friend bool operator<(const heavy& a, const heavy& b) { return *a.p < *b.p; }
    friend bool operator==(const heavy& a, const heavy& b) { return *a.p == *b.p; }
};
struct alignas(64) wide {
    int v;
    friend auto operator<=>(const wide&, const wide&) = default;
};

template<class K>
K make(int i) {
    if constexpr (std::is_same_v<K, std::string>) return "key " + std::to_string(i * 7919 % 100003) + (i % 3 ? "" : " with a tail that needs the heap");
    else return K{i};
}

// The same random changes to ours and std's.
template<class Ours, class Std>
class twins {
    using K = typename Ours::key_type;
    static constexpr int n = 3;
    Ours ours[n];
    Std std_[n];
    std::vector<typename Ours::node_type> out;
    std::vector<typename Std::node_type> std_out;
    std::mt19937 rng;
    int range;

    int pick(int below) { return static_cast<int>(rng() % static_cast<unsigned>(below)); }

    void put_back(int x) {
        if (out.empty()) return;
        const auto j = pick(static_cast<int>(out.size()));
        const K* const address = std::addressof(out[j].value());
        if constexpr (Ours::multi) {
            CHECK(std::addressof(*ours[x].insert(std::move(out[j]))) == address);
            std_[x].insert(std::move(std_out[j]));
        } else {
            auto r = ours[x].insert(std::move(out[j]));
            CHECK(r.inserted == std_[x].insert(std::move(std_out[j])).inserted);
            CHECK(out[j].empty());
            CHECK(std::addressof(r.inserted ? *r.position : r.node.value()) == address);
        }
        out.erase(out.begin() + j);
        std_out.erase(std_out.begin() + j);
    }
    void take_out(int x, const K& k) {
        auto node = ours[x].extract(k);
        auto std_node = std_[x].extract(k);
        CHECK(node.empty() == std_node.empty());
        if (!node) return;
        CHECK(node.value() == k);
        out.push_back(std::move(node));
        std_out.push_back(std::move(std_node));
    }
    void merge_two(int x, int y) {
        if (x == y) return ours[x].merge(ours[x]);
        ours[x].merge(ours[y]);
        std_[x].merge(std_[y]);
        same(y);
    }
    // The source is gone by the time its iterators are used.
    void merge_temporary(int x) {
        std::vector<std::pair<typename Ours::const_iterator, const K*>> held;
        {
            Ours more;
            Std std_more;
            for (int i = pick(80); i; --i) {
                const K k = make<K>(pick(range));
                more.insert(k);
                std_more.insert(k);
            }
            for (auto it = more.begin(); it != more.end(); ++it)
                if (Ours::multi || !ours[x].contains(*it)) held.push_back({it, std::addressof(*it)});
            ours[x].merge(std::move(more));
            std_[x].merge(std::move(std_more));
        }
        for (const auto& [it, address] : held) {
            CHECK(std::addressof(*it) == address);
            if constexpr (!Ours::multi) {
                const auto same_one = ours[x].find(*address);
                CHECK(it == same_one && std::next(it) == std::next(same_one));
                if (it != ours[x].begin()) CHECK(std::prev(it) == std::prev(same_one));
            } else if (auto next = std::next(it); next != ours[x].end()) CHECK(!(*next < *it));
        }
    }
    void same(int x) {
        CHECK(ours[x].size() == std_[x].size());
        CHECK(std::equal(ours[x].begin(), ours[x].end(), std_[x].begin(), std_[x].end()));
        CHECK(std::equal(ours[x].rbegin(), ours[x].rend(), std_[x].rbegin(), std_[x].rend()));
    }

public:
    twins(unsigned seed, int range) : rng(seed), range(range) {}

    void run(int steps) {
        for (int i = 0; i < steps; ++i) {
            const int x = pick(n), y = pick(n), what = pick(100);
            const K k = make<K>(pick(range));
            if (what < 45) {
                ours[x].insert(k);
                std_[x].insert(k);
            } else if (what < 60) CHECK(ours[x].erase(k) == std_[x].erase(k));
            else if (what < 74) take_out(x, k);
            else if (what < 91) put_back(x);
            else if (what < 93) merge_two(x, y);
            else if (what < 96) merge_temporary(x);
            else if (what < 97) {
                ours[x] = ours[y];
                std_[x] = std_[y];
            } else if (what < 98) {
                std::swap(ours[x], ours[y]);
                std::swap(std_[x], std_[y]);
            } else if (what < 99) {
                Ours moved(std::move(ours[x]));
                ours[x] = std::move(moved);
            } else if (pick(4) == 0) {
                ours[x].clear();
                std_[x].clear();
            }
            if (i % 32 == 0) for (int j = 0; j < n; ++j) same(j);
        }
    }
};

template<class K>
void random_changes() {
    for (unsigned seed = 1; seed <= 3; ++seed)
        for (const int range : {4, 30, 120, 2000}) {
            twins<vibes::set<K>, std::set<K>>(seed, range).run(4000);
            twins<vibes::multiset<K>, std::multiset<K>>(seed, range).run(1500);
        }
}

struct counting : std::pmr::memory_resource {
    std::size_t bytes = 0, calls = 0;
    void* do_allocate(std::size_t n, std::size_t align) override {
        bytes += n;
        ++calls;
        return std::pmr::new_delete_resource()->allocate(n, align);
    }
    void do_deallocate(void* p, std::size_t n, std::size_t align) override {
        bytes -= n;
        std::pmr::new_delete_resource()->deallocate(p, n, align);
    }
    bool do_is_equal(const memory_resource& o) const noexcept override { return this == &o; }
};

void maps() {
    counting memory;
    {
        vibes::pmr::map<int, std::pmr::string> a(&memory), b(&memory);
        for (int i = 0; i < 300; ++i) a.emplace(i, "some text that is too long for the string itself");
        auto node = a.extract(3);
        node.key() = 1000;
        node.mapped() = "new";
        const std::pmr::string* const address = &node.mapped();
        const auto [position, inserted, rest] = b.insert(std::move(node));
        CHECK(inserted && rest.empty() && &position->second == address && b.at(1000) == "new");
        b.merge(a);
        CHECK(a.empty() && b.size() == 300);

        vibes::pmr::multimap<int, std::pmr::string> c(&memory);
        c.merge(b);
        CHECK(c.size() == 300 && c.begin()->first == 0);
        auto first = c.extract(c.begin());
        const auto it = c.insert(c.end(), std::move(first)); // The hint is wrong.
        CHECK(it == c.begin() && c.size() == 300);
        first = c.extract(17);
        auto second = c.extract(18);
        swap(first, second);
        CHECK(first.key() == 18 && second.key() == 17);
        c.clear();
        CHECK(first.mapped().size() > 20); // Outlives the others.
    }
    CHECK(memory.bytes == 0);
}

// What was erased is not kept for ever when elements only come from elsewhere.
void queue() {
    counting memory;
    vibes::pmr::map<long, long> from(&memory), to(&memory);
    std::size_t most = 0;
    for (long i = 0; i < 100'000; ++i) {
        from.emplace(i, i);
        to.insert(from.extract(i));
        if (i >= 200) to.erase(i - 200);
        most = std::max(most, memory.bytes);
    }
    CHECK(most < 40'000);
}

void queries() {
    vibes::set<int, std::less<>> a{1, 2, 3};
    vibes::multiset<int, std::greater<>> b{3, 4, 4};
    a.merge(b);
    CHECK(a.size() == 4 && b.size() == 2);
    static_assert(std::is_same_v<decltype(a)::node_type, decltype(b)::node_type>);
#if __cplusplus > 202002L
    CHECK(a.extract(2L).value() == 2);
#endif
    CHECK(!a.extract(77));
}

// Elements that can't be assigned to. The containers must do without.
struct fixed : heavy {
    using heavy::heavy;
    fixed(const fixed&) = default;
    fixed& operator=(const fixed&) = delete;
};
template<class S>
void without_assignment() {
    S a, b;
    for (int i = 0; i < 100; ++i) a.insert(fixed(i)), b.insert(fixed(i + 50));
    S c = a;
    b.insert(a.extract(fixed(7)));
    a.merge(b);
    a.erase(a.begin());
    CHECK(c.size() == 100 && a.size() + b.size() == 199 && a.contains(fixed(120)));
}
void aligned() {
    without_assignment<vibes::set<fixed>>();
    without_assignment<vibes::multiset<fixed>>();
    vibes::set<wide> s;
    for (int i = 0; i < 100; ++i) s.insert(wide{i});
    auto node = s.extract(wide{5});
    CHECK(reinterpret_cast<std::uintptr_t>(&node.value()) % 64 == 0);
    node.value().v = 500;
    s.insert(std::move(node));
    CHECK(s.size() == 100 && s.rbegin()->v == 500);
}

// Global containers may be filled before the function that uses nodes has run, or even
// before its file's own globals exist.
struct early_key { int v; friend auto operator<=>(const early_key&, const early_key&) = default; };
vibes::set<early_key> early = [] {
    vibes::set<early_key> s;
    for (int i = 0; i < 500; ++i) s.insert({i});
    return s;
}();
void globals() {
    const early_key* const address = &*early.find({250});
#if defined(__cpp_exceptions) && !VIBES_NODE_SIGNS
    // Without ELF the order in which globals are made decides whether this one knew. If not, it refuses and
    // stays as it is.
    if (!vibes::detail::nodes::always) try {
        early.insert(early.extract(early.begin()));
    } catch (const std::logic_error&) {
        CHECK(early.size() == 500);
        return;
    }
#endif
    auto node = early.extract({250});
    CHECK(&node.value() == address && early.size() == 499);
}

// Programs without nodes keep the shared blocks, and so do other types in programs with them. Types of an
// unnamed namespace are a case of their own, because no linker can drop what a compiler makes for them.
struct unrelated {
    short v;
    friend bool operator<(const unrelated& a, const unrelated& b) { return a.v < b.v; }
};
template<class Set>
void keeps_blocks() {
    counting memory;
    Set s(&memory);
    for (short i = 0; i < 1000; ++i) s.insert(typename Set::value_type{i});
    CHECK(memory.calls < 60);
}
void others_pay_nothing() {
#if !defined(VIBES_NODE_HANDLES) || !VIBES_NODE_HANDLES
    keeps_blocks<vibes::pmr::set<short>>();
    keeps_blocks<vibes::pmr::set<unrelated>>();
    keeps_blocks<vibes::pmr::multiset<unrelated>>();
#endif
}

// As if the container came from a library that was loaded later. With ELF the flag alone doesn't decide,
// and ../ordered/plugin.cpp loads a real one.
void strangers() {
#if defined(__cpp_exceptions) && !VIBES_NODE_SIGNS
    using set = vibes::set<char>;
    auto& find = vibes::detail::nodes::linked<vibes::detail::bminus::ordered_nodes<char, void, std::less<char>, std::allocator<char>>>::find;
    const auto found = find;
    CHECK(found);
    find = nullptr;
    set shared{'a', 'b', 'c'};
    find = found;
    set own{'d'};
    int refused = 0;
    try { (void)shared.extract('b'); } catch (const std::logic_error&) { ++refused; }
    try { own.merge(shared); } catch (const std::logic_error&) { ++refused; }
    try { shared.merge(own); } catch (const std::logic_error&) { ++refused; }
    CHECK(refused == 3 && shared.size() == 3 && own.size() == 1);
    shared.clear(); // Starts again.
    shared.merge(own);
    CHECK(shared.size() == 1 && own.empty());
#endif
}

// A map can be a member of its own mapped type.
struct trie {
    vibes::map<char, trie> children;
};
void recursive() {
    trie t;
    t.children['a'].children['b'];
    trie u = t;
    u.children.at('a').children['c'];
    t.children.at('a').children.merge(u.children.at('a').children);
    auto node = t.children.extract('a');
    CHECK(node.mapped().children.size() == 2 && t.children.empty());
}

// Running out of memory or an exception from the caller's functions must lose no element,
// and leave both containers in order.
#if defined(__cpp_exceptions)
int calls_left = -1; // Until one of the caller's functions throws, or -1 for never.
void maybe_throw() {
    if (calls_left >= 0 && calls_left-- == 0) throw 1;
}
struct touchy {
    bool operator()(int a, int b) const { maybe_throw(); return a < b; }
};
template<class Set, class F>
void fail_at_every_step(int size, F change) {
    for (int* fuse : {&calls_left, &faults::left}) {
        for (int step = 0;; ++step) {
            {
                Set a, b;
                for (int i = 0; i < size; ++i) {
                    a.insert(i);
                    b.insert(i * 3);
                }
                const std::size_t before = a.size() + b.size();
                typename Set::node_type node;
                bool finished = true;
                *fuse = step;
                try { change(a, b, node); } catch (...) { finished = false; }
                *fuse = -1;
                for (Set* s : {&a, &b}) {
                    std::size_t n = 0;
                    for (const int& k : *s) {
                        CHECK(&*s->find(k) == &k || s->count(k) > 1);
                        ++n;
                    }
                    CHECK(n == s->size());
                }
                CHECK(a.size() + b.size() + !node.empty() == before);
                if (finished) break;
            }
            CHECK(faults::live[0] == 0);
        }
        CHECK(faults::live[0] == 0);
    }
}
template<class Set>
void failures() {
    for (const int size : {1, 6, 47, 48, 49, 400}) {
        fail_at_every_step<Set>(size, [](Set& a, Set& b, auto&) { a.merge(b); });
        fail_at_every_step<Set>(size, [&](Set& a, Set&, auto& node) { node = a.extract(size / 2); });
        fail_at_every_step<Set>(size, [&](Set& a, Set& b, auto& node) {
            node = b.extract(b.find((size - 1) * 3));
            if constexpr (requires { a.insert(std::move(node)).node; }) node = std::move(a.insert(std::move(node)).node);
            else a.insert(std::move(node));
        });
    }
}
#endif

} // namespace

int main() {
    if (in_part(0)) random_changes<int>();
    if (in_part(1)) random_changes<std::string>();
    if (in_part(2)) random_changes<heavy>();
    if (in_part(3)) {
        maps();
        queue();
        queries();
        aligned();
        globals();
        others_pay_nothing();
        strangers();
        recursive();
#if defined(__cpp_exceptions)
        failures<vibes::set<int, touchy, faults::allocator<int>>>();
        failures<vibes::multiset<int, touchy, faults::allocator<int>>>();
#endif
    }
}
