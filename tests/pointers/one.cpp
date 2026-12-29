// Each container says what the tool should answer:
//   fast    nothing points to an element while the container changes
//   stable  something does
//   check   the tool cannot tell
#include "shared.hpp"

#include <algorithm>
#include <functional>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

void use(const void*);
void use(long);
int number();
using text = std::string;

// ---------------------------------------------------- pointers in variables

long read_then_insert() {
    std::map<int, long> m; // expect: fast
    m[1] = 2;
    long& x = m[1];
    const long y = x;
    m[2] = y;
    return m.at(2);
}
long insert_between() {
    std::map<int, long> m; // expect: stable
    long& x = m[1];
    m[2] = 3;
    return x;
}
long pointer_between() {
    std::map<int, long> m; // expect: stable
    m[1] = 1;
    const long* x = &m.find(1)->second;
    m.erase(5);
    return *x;
}
long copy_between() {
    std::map<int, long> m; // expect: fast
    m[1] = 1;
    const long x = m[1];
    m.erase(5);
    return x;
}
long replaced_pointer() {
    std::map<int, long> m; // expect: fast
    long* x = &m[1];
    use(*x);
    m[2] = 3;
    x = &m[1];
    return *x;
}
long only_on_one_path(bool b) {
    std::map<int, long> m; // expect: stable
    long* x = nullptr;
    if (b) x = &m[1];
    m[2] = 3;
    return x ? *x : 0;
}
void other_container() {
    std::map<int, long> m; // expect: fast
    std::map<int, long> n; // expect: fast
    long& x = m[1];
    n[1] = 2;
    x = 3;
}
void in_a_loop() {
    std::map<int, long> m; // expect: stable
    long* last = nullptr;
    for (int i = 0; i < 10; ++i) {
        long& x = m[i];
        if (last) x += *last;
        last = &x;
    }
}
void pointer_values() {
    std::map<int, long*> m; // expect: fast
    long a = 0;
    m[1] = &a;
    long* x = m[1]; // Points to a, not into the map.
    m[2] = &a;
    *x = 3;
}
void view_of_a_string() {
    std::map<int, text> m; // expect: stable
    std::string_view v = m[1];
    m[2] = "two";
    use(static_cast<long>(v.size()));
}
void inside_a_vector() {
    std::map<int, std::vector<long>> m; // expect: fast
    m[1] = {1, 2, 3};
    long& x = m[1][2]; // On the heap, and the vector takes it along when it moves.
    m[2] = {};
    x = 3;
}
void vector_itself() {
    std::map<int, std::vector<long>> m; // expect: stable
    auto& v = m[1];
    m[2] = {};
    v.push_back(1);
}
void kept_in_a_local_vector() {
    std::map<int, long> m; // expect: stable
    std::vector<long*> all;
    for (int i = 0; i < 10; ++i) all.push_back(&m[i]);
    for (long* x : all) *x = 1;
}
void kept_after_the_last_change() {
    std::map<int, long> m; // expect: fast
    for (int i = 0; i < 10; ++i) m[i] = i;
    std::vector<const long*> all;
    for (const auto& [k, v] : m) all.push_back(&v);
    for (const long* x : all) use(*x);
}

void values_of_elements() {
    std::unordered_map<account*, double> m; // expect: fast
    std::vector<std::pair<double, account*>> all;
    for (const auto& x : m) all.push_back({x.second, x.first}); // Copies of pointers to elsewhere.
    m.reserve(100);
    for (const auto& x : all) use(x.second);
}
void append(std::vector<account*>& to, const std::vector<account*>& from) { to.insert(to.end(), from.begin(), from.end()); }
void copied_by_a_function() {
    std::map<int, std::vector<account*>> m; // expect: fast
    std::vector<account*> all;
    append(all, m[1]);
    m[2] = {};
    use(all.front());
}
void pointers_in_another_map() {
    std::map<int, long> m; // expect: stable
    std::map<text, long*> names; // expect: fast
    names["one"] = &m[1];
    m[2] = 1;
    for (const auto& [name, x] : names) *x = 1;
}

// --------------------------------------------------------- one expression

void assign_strings() {
    std::map<int, text> m; // expect: stable
    m[1] = m[2]; // m[2] is found first, then m[1] may be inserted.
}
void assign_numbers() {
    std::map<int, long> m; // expect: fast
    m[1] = m[2]; // The number is read before m[1] is inserted.
}
void size_as_value() {
    std::map<text, long> m; // expect: fast
    m["a"] = static_cast<long>(m.size());
}
long add_two() {
    std::map<int, long> m; // expect: stable
    return m[1] + m[2]; // Both may be inserted before either is read.
}
void take_two(const text&, const text&);
void two_arguments() {
    std::map<int, text> m; // expect: stable
    take_two(m[1], m[2]);
}
void object_and_argument() {
    std::map<int, text> m; // expect: stable
    m[1].append(m[2]);
}
void reference_on_the_left() {
    std::map<int, long> m; // expect: stable
    long& x = m[1];
    x = m[2]; // x was taken before.
}
void own_element_as_argument() {
    std::map<int, text> m; // expect: fast
    m.emplace(1, m[2]); // The containers allow this.
}

// -------------------------------------------------------------- iterators

void erase_in_a_loop() {
    std::map<int, long> m; // expect: fast
    for (auto it = m.begin(); it != m.end();) {
        if (it->second) it = m.erase(it);
        else ++it;
    }
}
void erase_with_increment() {
    std::map<int, long> m; // expect: fast
    for (auto it = m.begin(); it != m.end();) {
        if (it->second) m.erase(it++); // it is used after a change, but finds its key again.
        else ++it;
    }
}
void erase_with_increment_strings() {
    std::map<text, long> m; // expect: stable
    for (auto it = m.begin(); it != m.end();) {
        if (it->second) m.erase(it++); // With strings it does not.
        else ++it;
    }
}
void pairs_are_small_keys() {
    std::set<std::pair<double, long>> s; // expect: fast
    const auto it = s.emplace(1.0, 2).first;
    s.emplace(3.0, 4);
    s.erase(it);
}
void large_keys_are_not() {
    struct key { long a, b, c; bool operator<(const key& o) const { return a < o.a; } };
    std::set<key> s; // expect: stable
    const auto it = s.insert({1, 2, 3}).first;
    s.insert({4, 5, 6});
    s.erase(it);
}
void insert_while_walking() {
    std::set<text> s; // expect: stable
    for (const auto& x : s) if (x.size() > 3) s.insert(x + "!");
}
void insert_and_test() {
    std::set<text> s; // expect: fast
    const auto [it, added] = s.insert("a");
    s.insert("b");
    if (added) use(1);
}
void insert_and_use() {
    std::set<text> s; // expect: stable
    const auto [it, added] = s.insert("a");
    s.insert("b");
    use(static_cast<long>(it->size()));
}
void keep_the_end() {
    std::set<text> s; // expect: fast
    const auto end = s.end();
    s.insert("a");
    if (s.find("b") == end) use(1);
}
void small_key_of_a_set() {
    std::set<int> s; // expect: fast
    const auto& smallest = *s.begin(); // A copy with fastset.
    s.insert(3);
    use(smallest);
}
void string_key_of_a_set() {
    std::set<text> s; // expect: stable
    const auto& smallest = *s.begin();
    s.insert("a");
    use(static_cast<long>(smallest.size()));
}
void copy_that_is_none() {
    std::map<int, long> m; // expect: stable
    auto [k, v] = *m.begin(); // fastmap's iterators return a pair of references.
    m.erase(m.begin());
    use(v);
}
void copy_that_is_one() {
    std::map<int, long> m; // expect: fast
    std::pair<int, long> first = *m.begin();
    m.erase(m.begin());
    use(first.second);
}
void unordered_iterators() {
    std::unordered_map<text, long> m; // expect: fast
    for (auto it = m.begin(); it != m.end();) {
        if (it->second) it = m.erase(it);
        else ++it;
    }
}
void unordered_reference() {
    std::unordered_map<text, long> m; // expect: stable
    long& x = m["a"];
    m["b"] = 1;
    x = 2;
}
void unordered_reserve() {
    std::unordered_set<int> s; // expect: stable
    const int* x = &*s.insert(1).first;
    s.reserve(1000);
    use(*x);
}

// -------------------------------------------------------------- functions

void through_a_class() {
    bank b;
    account& a = b.open(1);
    b.open(2);
    a.balance = 3;
}
void one_at_a_time() {
    ledger l;
    l.entry(1) = 2;
    long& e = l.entry(2);
    e += 3;
}
void passed_to_a_helper() {
    std::map<int, long> m; // expect: stable
    long& x = m[1];
    grow(m);
    x = 2;
}
void only_one_is_passed() {
    std::map<int, long> m; // expect: fast
    std::map<int, long> n; // expect: fast
    long& x = m[1];
    grow(n);
    x = 2;
}
void change_then_read(std::map<int, long>& m, const long& x) {
    m[7] = 1;
    use(x);
}
void read_then_change(std::map<int, long>& m, const long& x) {
    m[7] = x;
}
void needed_inside() {
    std::map<int, long> m; // expect: stable
    change_then_read(m, m.at(1));
}
void not_needed_inside() {
    std::map<int, long> m; // expect: fast
    read_then_change(m, m.at(1));
}
struct watcher : listener {
    std::map<int, long> seen; // expect: check
    void changed(int key) override { seen[key]++; }
    void tell(listener& l) {
        long& x = seen[0];
        l.changed(1); // Perhaps this same object.
        x++;
    }
};
struct guard {
    explicit guard(long& x) : x_(x) {}
    void set(long v) { x_ = v; }
    long& x_;
};
void held_by_an_object() {
    std::map<int, long> m; // expect: stable
    guard g(m[1]);
    m[2] = 1;
    g.set(3);
}
void object_is_done() {
    std::map<int, long> m; // expect: fast
    { guard g(m[1]); g.set(3); }
    m[2] = 1;
}
template<class Map>
void generic(Map& m) {
    auto& x = m[1];
    m[2] = 1;
    x = 3;
}
void through_a_template() {
    std::map<int, long> m; // expect: stable
    generic(m);
}

// ---------------------------------------------------------------- lambdas

void lambda_changes() {
    std::map<int, long> m; // expect: stable
    const auto insert = [&](int k) { m[k] = 1; };
    long& x = m[1];
    insert(2);
    x = 3;
}
void lambda_in_an_algorithm() {
    std::map<text, long> m; // expect: stable
    std::for_each(m.begin(), m.end(), [&](const auto& x) { if (x.second) m.erase(x.first); });
}
void lambda_holds_it() {
    std::map<int, long> m; // expect: stable
    long& x = m[1];
    const auto read = [&x] { return x; };
    m[2] = 1;
    use(read());
}
void lambda_inside() {
    std::map<int, long> m; // expect: stable
    long& x = m[1];
    const auto both = [&] { m[2] = 1; use(x); };
    both();
}
void lambda_reads() {
    std::map<int, long> m; // expect: fast
    m[1] = 2;
    long sum = 0;
    std::for_each(m.begin(), m.end(), [&](const auto& x) { sum += x.second; });
    m[2] = sum;
}

// ---------------------------------------------------------------- members

class keeps_a_pointer {
    std::map<int, account> all_; // expect: check
    account* current_ = nullptr;

public:
    void select(int id) { current_ = &all_[id]; }
    void add(int id) { all_[id]; }
    long balance() const { return current_->balance; }
};
class never_changes {
    const std::map<int, account> all_; // expect: fast
    const account* current_ = nullptr;

public:
    explicit never_changes(std::map<int, account> m) : all_(std::move(m)) {} // expect: fast
    void select(int id) { current_ = &all_.at(id); }
    long balance() const { return current_->balance; }
};
struct two_maps {
    std::map<int, long> a, b; // expect: fast
    void copy() { for (const auto& [k, v] : a) b[k] = v; }
};
struct nested {
    std::map<int, std::map<int, long>> outer; // expect: stable
    void run() {
        auto& inner = outer[1];
        outer[2][3] = 1;
        inner[4] = 1;
    }
};
struct list_of_maps {
    std::vector<std::map<int, long>> all; // expect: check
    long run(std::size_t i, std::size_t j) {
        long& x = all[i][1];
        all[j][2] = 1; // Another map, if i != j.
        return x;
    }
};
struct different_parts {
    struct part { std::map<int, long> m; }; // expect: fast
    part left, right;
    void run() {
        long& x = left.m[1];
        right.m[2] = 1;
        x = 2;
    }
};
struct index_by_pointer {
    std::map<int, account> by_id; // expect: check
    std::map<text, account*> by_name; // expect: fast
    void add(int id, const text& name) {
        account& a = by_id[id];
        a.owner = name;
        by_name[name] = &a;
    }
};
struct derived : std::map<int, long> {
    void run() {
        long& x = (*this)[1];
        insert({2, 3});
        x = 1;
    }
};
void run_derived() {
    derived d; // expect: stable
    d.run();
}
void node_handles() {
    std::map<int, long> m; // expect: stable
    auto n = m.extract(1);
    n.key() = 2;
    m.insert(std::move(n));
}
void inserter() {
    std::set<int> s; // expect: fast
    const std::vector<int> v{1, 2, 3};
    std::copy(v.begin(), v.end(), std::inserter(s, s.end()));
}
void unseen(std::map<int, long>& m);
void passed_to_unseen_code() {
    std::map<int, long> m; // expect: check
    long& x = m[1];
    unseen(m);
    x = 1;
}
template<class F, class G>
void call_both(F f, G g) { f(); g(); }
void two_lambdas() {
    std::map<int, long> m; // expect: stable
    long& x = m[1];
    call_both([&] { m[2] = 1; }, [&] { m[3] = 1; });
    x = 2;
}
void an_iterator_owns_nothing() {
    std::map<int, std::map<int, long>> m; // expect: fast
    std::map<int, std::map<int, long>>::iterator i = m.find(1);
    if (i != m.end()) use(i->second.size());
}
void several_equal_keys() {
    std::multimap<int, long> m; // expect: fast
    m.insert({1, 2});
    use(m.count(1));
}
