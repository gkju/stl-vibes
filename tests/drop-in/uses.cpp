// Code that is fine with libstdc++ and has to stay fine: what programs do with the
// types themselves, rather than with their elements.
#include <functional>
#include <map>
#include <memory_resource>
#include <regex>
#include <set>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>

#include <bits/stdc++.h>

#include "../sequence/check.hpp"

namespace {

// Members of a type that isn't complete yet.
struct Node {
    std::map<std::string, Node> children;
    std::multimap<int, Node> more;
    std::unordered_map<int, Node> others;
    std::unordered_multimap<int, Node> even_more;
    int value = 0;
};

template<class T> struct is_map : std::false_type {};
template<class K, class T, class C, class A> struct is_map<std::map<K, T, C, A>> : std::true_type {};
template<class T> struct is_table : std::false_type {};
template<class K, class T, class H, class E, class A> struct is_table<std::unordered_map<K, T, H, E, A>> : std::true_type {};
template<template<class...> class M> struct holds { M<int, int> m; };

static_assert(is_map<std::map<int, int>>::value && !is_map<std::multimap<int, int>>::value);
static_assert(is_table<std::unordered_map<int, int>>::value);

struct Key {
    int a;
    friend bool operator<(Key x, Key y) { return x.a < y.a; }
};

// Can only give out one node at a time, like a simple pool.
template<class T>
struct one_by_one {
    using value_type = T;
    int id;
    one_by_one(int i = 0) : id(i) {}
    template<class U> one_by_one(const one_by_one<U>& o) : id(o.id) {}
    T* allocate(std::size_t n) {
        CHECK(n == 1 || std::is_pointer_v<T>); // A hash table's buckets are pointers.
        return std::allocator<T>().allocate(n);
    }
    void deallocate(T* p, std::size_t n) { std::allocator<T>().deallocate(p, n); }
    template<class U> bool operator==(const one_by_one<U>& o) const { return id == o.id; }
};

// The whole interface, extract and merge included, as these keep the original.
template<class M>
void own_allocator(M m) {
    m[1] = 2;
    m.emplace(2, 3);
    m.insert({4, 5});
    M n(m);
    n = m;
    M o(std::move(n));
    o = {{1, 1}, {2, 2}};
    swap(o, m);
    std::swap(o, m);
    CHECK(m.size() == 3 && o.size() == 2 && m != o && m == M(m));
    auto node = m.extract(4);
    CHECK(node.mapped() == 5);
    o.insert(std::move(node));
    m.merge(o);
    std::erase_if(m, [](const auto& p) { return p.first == 1; });
    CHECK(m.size() == 2 && !m.contains(1) && m.at(4) == 5);
}

} // namespace

std::map<int, int> returned() { return {{1, 2}, {3, 4}}; }

int main() {
    Node n;
    n.children["a"].children["b"].value = 3;
    n.more.emplace(1, Node());
    n.others[1].value = 2;
    CHECK(Node(n).children.at("a").children.at("b").value == 3);

    holds<std::map> h;
    h.m[1] = 2;
    std::map m{std::pair{1, 2}, {3, 4}};
    std::set s{3, 1, 2}, t(s.begin(), s.end());
    static_assert(std::is_same_v<decltype(m), std::map<int, int>> && std::is_same_v<decltype(t), std::set<int>>);
    CHECK(s == t && m == returned());
    std::erase_if(m, [](const auto& p) { return p.first == 1; });
    CHECK(m.size() == 1);
    t.clear();
    std::swap(s, t);
    swap(s, t);
    CHECK(s.size() == 3 && *s.begin() == 1 && *s.rbegin() == 3);
    CHECK((std::set<Key>{{2}, {1}, {2}}.size() == 2));
    CHECK((std::map<int, int, bool (*)(int, int)>([](int a, int b) { return a > b; }).empty()));
    std::multiset<int> many{1, 1, 2};
    CHECK(many.count(1) == 2);
    std::unordered_multimap<int, int> table{{1, 1}, {1, 2}};
    CHECK(table.count(1) == 2);
    std::unordered_multiset<int> bag{1, 1};
    bag.merge(std::unordered_set<int>{1, 2});
    CHECK(bag.count(1) == 3 && bag.count(2) == 1);

    std::pmr::monotonic_buffer_resource memory;
    std::pmr::map<std::pmr::string, int> words(&memory);
    words["a"] = 1;
    std::pmr::unordered_map<int, int> numbers(&memory);
    numbers[1] = 2;
    CHECK(words.size() == 1 && numbers.at(1) == 2);

    using pair = std::pair<const int, int>;
    own_allocator(std::map<int, int, std::less<int>, one_by_one<pair>>(one_by_one<pair>(3)));
    own_allocator(std::unordered_map<int, int, std::hash<int>, std::equal_to<int>, one_by_one<pair>>());
    std::set<int, std::less<int>, one_by_one<int>> own{2, 1};
    std::multiset<int, std::less<int>, one_by_one<int>> own_many{1, 1};
    std::unordered_set<int, std::hash<int>, std::equal_to<int>, one_by_one<int>> own_table{1, 2};
    std::unordered_multiset<int, std::hash<int>, std::equal_to<int>, one_by_one<int>> own_bag{1, 1};
    std::unordered_multimap<int, int, std::hash<int>, std::equal_to<int>, one_by_one<pair>> own_pairs{{1, 1}, {1, 2}};
    CHECK(own.size() + own_many.size() + own_table.size() + own_bag.size() + own_pairs.size() == 10);

    // libstdc++'s own users of the containers.
    const std::string text = "aab";
    CHECK(std::regex_match(text, std::regex("[a]+b")));
    CHECK(std::search(text.begin(), text.end(), std::boyer_moore_searcher(text.begin() + 1, text.end())) == text.begin() + 1);
}
