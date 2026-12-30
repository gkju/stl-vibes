// extract, insert(node) and merge, next to std's containers. Elements keep their addresses and
// handles outlive tables. Tables with other hash functions, which may save hashes or not, take
// each other's elements.
#include <vibes/unordered.hpp>

#include "../faults.hpp"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory_resource>
#include <random>
#include <string>
#include <unordered_map>
#include <unordered_set>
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

// Neither movable nor quiet, so the tables can't take shortcuts.
struct heavy {
    int* p;
    heavy(int v) : p(new int(v)) {}
    heavy(const heavy& o) : p(new int(*o.p)) {}
    heavy& operator=(const heavy& o) { *p = *o.p; return *this; } // libc++'s copies of a set need it.
    ~heavy() { delete p; }
    friend bool operator==(const heavy& a, const heavy& b) { return *a.p == *b.p; }
};
struct alignas(64) wide {
    int v;
    friend bool operator==(const wide&, const wide&) = default;
};
struct plain {
    int v, more = 7;
    friend bool operator==(const plain&, const plain&) = default;
};

int number(int v) { return v; }
int number(const heavy& v) { return *v.p; }
int number(const wide& v) { return v.v; }
int number(const plain& v) { return v.v; }
std::size_t number(const std::string& v) { return std::hash<std::string>()(v); }

struct quick {
    template<class K> std::size_t operator()(const K& k) const noexcept { return static_cast<std::size_t>(number(k)) * 0x9e3779b97f4a7c15u; }
};
struct slow { // Can throw, as far as the table knows, and has many collisions.
    template<class K> std::size_t operator()(const K& k) const { return static_cast<std::size_t>(number(k)) % 17; }
};

template<class K>
K make(int i) {
    if constexpr (std::is_same_v<K, std::string>) return "key " + std::to_string(i * 7919 % 100003) + (i % 3 ? "" : " with a tail that needs the heap");
    else return K{i};
}

// The same random changes to ours and std's.
template<class K, class Hash>
class twins {
    using first = vibes::unordered_set<K, Hash>;
    using second = vibes::unordered_set<K, slow>;
    using reference = std::unordered_set<K, quick>;
    static_assert(std::is_same_v<typename first::node_type, typename second::node_type>);

    first ours[2];
    second other;
    reference std_[3];
    std::vector<typename first::node_type> out;
    std::vector<typename reference::node_type> std_out;
    std::mt19937 rng;
    int range;

    int pick(int below) { return static_cast<int>(rng() % static_cast<unsigned>(below)); }
    template<class F>
    void with(int x, F f) {
        if (x < 2) f(ours[x], std_[x]);
        else f(other, std_[x]);
    }

    void put_back(auto& s, auto& r) {
        if (out.empty()) return;
        const auto j = pick(static_cast<int>(out.size()));
        const K* const address = std::addressof(out[j].value());
        auto [position, inserted, node] = s.insert(std::move(out[j]));
        CHECK(inserted == r.insert(std::move(std_out[j])).inserted);
        CHECK(out[j].empty());
        CHECK(std::addressof(inserted ? *position : node.value()) == address);
        out.erase(out.begin() + j);
        std_out.erase(std_out.begin() + j);
    }
    void take_out(auto& s, auto& r, const K& k) {
        const auto it = s.find(k);
        const K* const address = it == s.end() ? nullptr : std::addressof(*it);
        auto node = s.extract(k);
        auto std_node = r.extract(k);
        CHECK(node.empty() == std_node.empty());
        if (!node) return;
        CHECK(std::addressof(node.value()) == address && node.value() == k);
        out.push_back(std::move(node));
        std_out.push_back(std::move(std_node));
    }
    void merge_temporary(auto& s, auto& r) {
        first more;
        reference std_more;
        std::vector<const K*> moved;
        for (int i = pick(80); i; --i) {
            const K k = make<K>(pick(range));
            more.insert(k);
            std_more.insert(k);
        }
        for (const K& k : more) if (!s.contains(k)) moved.push_back(std::addressof(k));
        s.merge(std::move(more));
        r.merge(std_more);
        CHECK(more.size() == std_more.size());
        more.clear();
        for (const K* address : moved) CHECK(std::addressof(*s.find(*address)) == address);
    }
    void same(const auto& s, const auto& r) {
        CHECK(s.size() == r.size());
        std::size_t n = 0;
        for (const K& k : s) n += r.contains(k);
        CHECK(n == s.size());
        for (const K& k : r) CHECK(s.contains(k));
    }

public:
    twins(unsigned seed, int range) : rng(seed), range(range) {}

    void run(int steps) {
        for (int i = 0; i < steps; ++i) {
            const int x = pick(3), y = pick(3), what = pick(100);
            const K k = make<K>(pick(range));
            with(x, [&](auto& s, auto& r) {
                if (what < 45) CHECK(s.insert(k).second == r.insert(k).second);
                else if (what < 60) CHECK(s.erase(k) == r.erase(k));
                else if (what < 74) take_out(s, r, k);
                else if (what < 91) put_back(s, r);
                else if (what < 93) with(y, [&](auto& t, auto& std_t) {
                    s.merge(t);
                    if (x != y) r.merge(std_t);
                    same(t, std_t);
                });
                else if (what < 96) merge_temporary(s, r);
                else if (what == 96 && pick(4) == 0) {
                    s.clear();
                    r.clear();
                }
            });
            if (what == 97) {
                ours[0] = ours[1];
                std_[0] = std_[1];
            } else if (what == 98) {
                std::swap(ours[0], ours[1]);
                std::swap(std_[0], std_[1]);
            } else if (what == 99) {
                first moved(std::move(ours[0]));
                ours[0] = std::move(moved);
            }
            if (i % 32 == 0) for (int j = 0; j < 3; ++j) with(j, [&](auto& s, auto& r) { same(s, r); });
        }
    }
};

template<class K, class Hash = quick>
void random_changes() {
    for (unsigned seed = 1; seed <= 3; ++seed)
        for (const int range : {3, 9, 40, 900}) twins<K, Hash>(seed, range).run(4000);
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
        vibes::pmr::unordered_map<int, std::pmr::string> a(&memory), b(&memory);
        for (int i = 0; i < 300; ++i) a.emplace(i, "some text that is too long for the string itself");
        auto node = a.extract(3);
        node.key() = 1000;
        node.mapped() = "new";
        const std::pmr::string* const address = &node.mapped();
        const auto [position, inserted, rest] = b.insert(std::move(node));
        CHECK(inserted && rest.empty() && &position->second == address && b.at(1000) == "new");
        b.merge(a);
        CHECK(a.empty() && b.size() == 300);
        auto first = b.extract(b.begin()), second = b.extract(17);
        swap(first, second);
        CHECK(first.key() == 17);
        const auto it = b.insert(b.end(), std::move(first));
        CHECK(it->first == 17 && first.empty());
        b.clear();
        CHECK(!second.mapped().empty()); // Outlives the others.
    }
    CHECK(memory.bytes == 0);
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
    without_assignment<vibes::unordered_set<fixed, quick>>();
    without_assignment<vibes::unordered_multiset<fixed, quick>>();
    vibes::unordered_set<wide, quick> s;
    for (int i = 0; i < 100; ++i) s.insert(wide{i});
    auto node = s.extract(wide{5});
    CHECK(reinterpret_cast<std::uintptr_t>(&node.value()) % 64 == 0);
    node.value().v = 500;
    s.insert(std::move(node));
    CHECK(s.size() == 100 && s.contains(wide{500}) && !s.contains(wide{5}));
}

// Global containers may be filled before the function that uses nodes has run, or even
// before its file's own globals exist.
vibes::unordered_map<short, plain> early = [] {
    vibes::unordered_map<short, plain> m;
    for (short i = 0; i < 500; ++i) m.emplace(i, plain{i});
    return m;
}();
void globals() {
    const plain* const address = &early.at(250);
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
    auto node = early.extract(250);
    CHECK(&node.mapped() == address && early.size() == 499);
}

// Programs without nodes keep the shared blocks, and so do other types in programs with them. Types of an
// unnamed namespace are a case of their own, because no linker can drop what a compiler makes for them.
struct unrelated {
    short v;
    friend bool operator==(const unrelated&, const unrelated&) = default;
};
int number(const unrelated& v) { return v.v; }
template<class Set>
void keeps_blocks() {
    counting memory;
    Set s(&memory);
    for (short i = 0; i < 1000; ++i) s.insert(typename Set::value_type{i});
    CHECK(memory.calls < 60);
}
void others_pay_nothing() {
#if !defined(VIBES_NODE_HANDLES) || !VIBES_NODE_HANDLES
    keeps_blocks<vibes::pmr::unordered_set<short>>();
    keeps_blocks<vibes::pmr::unordered_set<unrelated, quick>>();
    keeps_blocks<vibes::pmr::unordered_multiset<unrelated, quick>>();
#endif
}

// As if the table came from a library that was loaded later. With ELF the flag alone doesn't decide,
// and ../ordered/plugin.cpp loads a real one.
void strangers() {
#if defined(__cpp_exceptions) && !VIBES_NODE_SIGNS
    using set = vibes::unordered_set<char>;
    auto& find = vibes::detail::nodes::linked<vibes::detail::hashing::hash_nodes<char, false, std::allocator<char>>>::find;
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

// A table can be a member of its own mapped type.
struct trie {
    vibes::unordered_map<char, trie> children;
};
struct multi_trie {
    vibes::unordered_multimap<char, multi_trie> children;
};
void recursive() {
    trie t;
    t.children['a'].children['b'];
    trie u = t;
    u.children.at('a').children.merge(t.children.at('a').children);
    auto node = u.children.extract('a');
    CHECK(node.mapped().children.size() == 1 && u.children.empty());
    multi_trie m;
    m.children.emplace('a', multi_trie());
    m.children.emplace('a', multi_trie());
    m.children.begin()->second.children.emplace('b', multi_trie());
    const multi_trie n = m;
    CHECK(n.children.count('a') == 2 && n.children.begin()->second.children.size() == 1);
}

// Running out of memory or an exception from the caller's functions must lose no element,
// and leave both containers in order.
#if defined(__cpp_exceptions)
int calls_left = -1; // Until one of the caller's functions throws, or -1 for never.
void maybe_throw() {
    if (calls_left >= 0 && calls_left-- == 0) throw 1;
}
struct touchy_hash {
    std::size_t operator()(int a) const { maybe_throw(); return static_cast<std::size_t>(a) * 0x9e3779b97f4a7c15u; }
};
struct touchy_equal {
    bool operator()(int a, int b) const { maybe_throw(); return a == b; }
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
    if (in_part(0)) {
        random_changes<int>();
        random_changes<int, std::hash<int>>();
        random_changes<plain>();
    }
    if (in_part(1)) {
        random_changes<std::string>();
        random_changes<std::string, std::hash<std::string>>();
    }
    if (in_part(2)) {
        random_changes<heavy>();
        random_changes<wide>();
        maps();
        aligned();
        globals();
        others_pay_nothing();
        strangers();
        recursive();
#if defined(__cpp_exceptions)
        failures<vibes::unordered_set<int, touchy_hash, touchy_equal, faults::allocator<int>>>();
#endif
    }
}
