// A program for the tool to rewrite. switch.py compares the types that containers get
// with the comments, first without options and then with --pick, and what the program
// prints before and after.
#ifdef NEVER
#include "missing.hpp"
#endif
#include <algorithm>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using std::printf;
using scores = std::map<std::string, int>; // becomes: fastmap

struct team {
    scores of;
    std::set<int> numbers; // becomes: fastset
    using walk = std::map<std::string, int>::const_iterator; // becomes: fastmap
};
int total(const scores& s) {
    int n = 0;
    for (team::walk i = s.begin(); i != s.end(); ++i) n += i->second;
    return n;
}
void raise_all(scores& s) {
    for (auto& p : s) ++p.second;
    for (auto& [name, n] : s) n += static_cast<int>(name.size());
}
template<class K>
int count_all(const std::map<K, int>& m) { // becomes: fastmap
    return static_cast<int>(m.size());
}

// Order is not seen, so a hash table would do.
int distinct(const std::vector<int>& v) {
    std::set<int> seen; // becomes: fastset, fast_unordered_set
    int n = 0;
    for (int x : v) n += seen.insert(x).second;
    return n;
}
int until(const std::vector<int>& v) {
    std::set<int> s; // becomes: fastset
    for (int x : v) s.insert(x);
    s.erase(s.find(5), s.end()); // Uses the order, although nothing calls begin().
    return static_cast<int>(s.size());
}
// Its own order.
int largest(const std::vector<int>& v) {
    std::set<int, std::greater<int>> s(v.begin(), v.end()); // becomes: fastset
    return *s.begin();
}

long kept() {
    std::map<int, long> m; // becomes: map
    long& a = m[1];
    for (int i = 2; i < 100; ++i) m[i] = i;
    a = 5;
    return m[1];
}
// With fastmap, p would be a pair of references, so the loop goes over vibes::values_of(m).
int changes_a_copy() {
    std::map<int, int> m{{1, 2}, {3, 4}}; // becomes: fastmap
    int n = 0;
    for (auto p : m) p.second *= 2, n += p.second;
    return n + m[1];
}
int reads_a_copy() {
    std::map<int, int> m{{1, 2}, {3, 4}}; // becomes: fastmap
    int n = 0;
    for (auto p : m) n += p.second;
    return n;
}
struct counted {
    int id;
    mutable int uses;
    bool operator<(const counted& o) const { return id < o.id; }
};
int changes_a_key() {
    std::set<counted> s{{1, 0}, {2, 0}}; // becomes: set
    for (const auto& c : s) ++c.uses;
    int n = 0;
    for (const auto& c : s) n += c.uses;
    return n;
}
int table_through_iterators() {
    std::unordered_map<int, int> m{{1, 2}, {3, 4}}; // becomes: fast_unordered_map
    for (auto& p : m) p.second = 7;
    for (auto p : m) p.second = 8; // Only copies.
    return m.at(1) + m.at(3);
}
int table() {
    std::unordered_map<int, int> m; // becomes: fast_unordered_map
    for (int i = 0; i < 50; ++i) m[i % 7] += i;
    return m[3];
}
int table_reference() {
    std::unordered_map<int, int> m{{1, 2}}; // becomes: unordered_map
    int& a = m.find(1)->second;
    for (int i = 2; i < 100; ++i) m[i] = i;
    a = 5;
    return m[1];
}
// A set for which a hash table would do, if its iterators returned copies like fastset's.
int smallest() {
    std::set<int> s{1}; // becomes: fastset
    const int& a = *s.find(1);
    for (int i = 2; i < 100; ++i) s.insert(i);
    return a;
}
int several() {
    std::multiset<int> s{1, 1, 2}; // becomes: multiset|std
    return static_cast<int>(s.count(1));
}
int handles() {
    std::set<int> a{1, 2}, b; // becomes: std
    b.insert(a.extract(1));
    return static_cast<int>(a.size() + b.size());
}
#define TABLE std::map<int, int> // becomes: std
int macro() {
    TABLE t;
    t[1] = 2;
    return t[1];
}
struct registry : std::map<int, int> { // becomes: std
    int get(int k) { return (*this)[k]; }
};
int on_the_heap() {
    auto* m = new std::map<int, int>; // becomes: map|std
    int& a = (*m)[1];
    (*m)[2] = 3;
    a = 4;
    const int n = (*m)[1];
    delete m;
    return n;
}
int nested() {
    std::map<int, std::vector<std::set<int>>> m; // becomes: fastmap fastset
    m[1].resize(2);
    m[1][0].insert(3);
    m[1][1].insert(4);
    int n = 0;
    for (const auto& [k, v] : m) for (const auto& s : v) for (int x : s) n += k * x;
    return n;
}
template<class T>
using by_id = std::map<int, T>; // becomes: std
int not_spelled_out() {
    by_id<int> m;
    std::set s{3, 4}; // becomes: std
    m[1] = 2;
    return m[1] + *s.begin();
}
// Two containers that one function takes need the same type.
void add(std::map<int, char>& m) { m[static_cast<int>(m.size())] = 'x'; } // becomes: map
int same_type() {
    std::map<int, char> safe, kept; // becomes: map
    char& c = kept[0];
    add(kept);
    add(safe);
    c = 'y';
    return kept[0] + safe[0];
}

struct limits { static const int undefined = 3; };
// Never called, because even std needs the constant's address under sanitizers.
inline long undefined(const std::vector<int>& v) { return std::count(v.begin(), v.end(), limits::undefined); } // std::count

int main() {
    team t;
    t.of = {{"b", 2}, {"a", 1}};
    t.numbers = {3, 1, 2};
    raise_all(t.of);
    std::vector<int> v{5, 3, 5, 9, 1};
    printf("%d %d %d\n", total(t.of), count_all(t.of), *t.numbers.begin());
    printf("%d %d %d %ld\n", distinct(v), until(v), largest(v), kept());
    printf("%d %d %d\n", changes_a_copy(), reads_a_copy(), changes_a_key());
    printf("%d %d %d %d %d\n", table_through_iterators(), table(), several(), handles(), not_spelled_out());
    printf("%d %d\n", table_reference(), smallest());
    registry r;
    printf("%d %d %d %d %d\n", macro(), r.get(1), on_the_heap(), nested(), same_type());
    namespace library = std;
    library::sort(v.begin(), v.end(), std::greater<>()); // vibes::sort
    std::sort(v.begin(), v.end()); // vibes::sort
    for (int x : v) printf("%d ", x);
    std::vector<std::string> words{"b", "a"};
    std::sort(words.begin(), words.end()); // std::sort
    printf("%s\n", words[0].c_str());
}
