// Small programs for check.py and switch.py, which run each one by itself: the
// lines up to the first "//#" and those of the program. After its name come the
// answers that the tool must give, in the order that the containers are declared.
// "check" and "stable" both keep a container away from the fast types.
//
// Most of these keep a pointer in a way that is hard to follow.

#include <algorithm>
#include <any>
#include <array>
#include <atomic>
#include <bitset>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <functional>
#include <future>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <memory_resource>
#include <mutex>
#include <new>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <typeinfo>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>
using std::printf;
template<class M>
void fill(M& m, int n = 2000) {
    for (int i = 100; i < 100 + n; ++i) m[i] = i;
}

//# transform_backinserter: stable
int main() {
    std::map<int, long> m;
    for (int i = 0; i < 5; ++i) m[i] = i;
    std::vector<long*> p;
    std::transform(m.begin(), m.end(), std::back_inserter(p), [](auto& e) { return &e.second; });
    fill(m);
    long s = 0;
    for (auto* x : p) s += *x;
    printf("%ld\n", s);
}

//# tie: check
int main() {
    std::map<int, std::string> m;
    std::string* p = nullptr;
    int n = 0;
    std::tie(p, n) = std::make_pair(&m[1], 2);
    *p = "hello";
    for (int i = 100; i < 2000; ++i) m[i] = "x";
    printf("%s\n", p->c_str());
}

//# tie_insert_strings: check
int main() {
    std::set<std::string> s;
    std::set<std::string>::iterator it;
    bool ok;
    std::tie(it, ok) = s.insert("hello");
    for (int i = 0; i < 2000; ++i) s.insert(std::to_string(i));
    printf("%s\n", it->c_str());
}

//# exchange: stable
int main() {
    std::map<int, long> m;
    m[1] = 7;
    long* p = nullptr;
    std::exchange(p, &m[1]);
    fill(m);
    printf("%ld\n", *p);
}

//# swap_ptr: stable
int main() {
    std::map<int, long> m;
    m[1] = 7;
    long* p = nullptr;
    long* q = &m[1];
    std::swap(p, q);
    fill(m);
    printf("%ld\n", *p);
}

//# raii_guard: stable
struct restore {
    long& r;
    long old;
    explicit restore(long& x) : r(x), old(x) {}
    ~restore() { r = old; }
};
long run(std::map<int, long>& m) {
    restore g(m[1]);
    m[1] = 5;
    fill(m);
    return m[1];
}
int main() {
    std::map<int, long> m;
    m[1] = 7;
    long a = run(m);
    printf("%ld %ld\n", a, m[1]);
}

//# ref_member_container: check
struct view {
    std::map<int, long>& m;
    explicit view(std::map<int, long>& x) : m(x) {}
    void grow() { fill(m); }
};
int main() {
    std::map<int, long> m;
    view v(m);
    long& a = m[1];
    a = 7;
    v.grow();
    printf("%ld\n", a);
}

//# ref_member_aggregate: check
struct view {
    std::map<int, long>& m;
};
void grow(view v) { fill(v.m); }
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    grow(view{m});
    printf("%ld\n", a);
}

//# ptr_member_aggregate: check
struct view {
    std::map<int, long>* m;
};
void grow(view v) { fill(*v.m); }
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    view v{&m};
    grow(v);
    printf("%ld\n", a);
}

//# alias_left_right: check
struct state {
    std::map<int, long> m;
};
struct node {
    state *left, *right;
    long run() {
        long& a = left->m[1];
        a = 7;
        fill(right->m);
        return a;
    }
};
int main() {
    state s;
    node n{&s, &s};
    printf("%ld\n", n.run());
}

//# global_ref: check
std::map<int, long> m;
long& first = m[1];
int main() {
    first = 7;
    fill(m);
    printf("%ld\n", first);
}

//# default_member_init: check
struct s {
    std::map<int, long> m;
    long* p = &m[1];
    long run() {
        *p = 7;
        fill(m);
        return *p;
    }
};
int main() {
    s x;
    printf("%ld\n", x.run());
}

//# ctor_member_init: check
struct s {
    std::map<int, long> m;
    long& p;
    s() : p(m[1]) {}
    long run() {
        p = 7;
        fill(m);
        return p;
    }
};
int main() {
    s x;
    printf("%ld\n", x.run());
}

//# catch_use: stable
void risky(std::map<int, long>& m) {
    fill(m);
    throw 1;
}
int main() {
    std::map<int, long> m;
    long* p = nullptr;
    try {
        p = &m[1];
        *p = 7;
        risky(m);
        p = nullptr;
    } catch (int) {
        if (p) printf("%ld\n", *p);
    }
}

//# optional_ref: stable
int main() {
    std::map<int, long> m;
    m[1] = 7;
    std::optional<std::reference_wrapper<long>> o = m[1];
    fill(m);
    printf("%ld\n", o->get());
}

//# rbegin_copy: fast
int main() {
    std::map<int, std::string> m{{1, "a"}, {2, "hello, a long string that is not small"}};
    auto last = *m.rbegin();
    m.erase(last.first);
    printf("%d %s\n", last.first, last.second.c_str());
}

//# rbegin_copy_change: fast
int main() {
    std::map<int, int> m{{1, 2}, {3, 4}};
    auto last = *m.rbegin();
    last.second = 9;
    printf("%d %d\n", last.second, m[3]);
}

//# lambda_by_value: fast
int main() {
    std::map<int, int> m{{1, 2}, {3, 4}};
    int n = 0;
    std::for_each(m.begin(), m.end(), [&](auto p) {
        p.second *= 2;
        n += p.second;
    });
    printf("%d %d\n", n, m[1]);
}

//# template_by_value: fast
template<class T> int twice(T p) {
    p.second *= 2;
    return p.second;
}
int main() {
    std::map<int, int> m{{1, 2}, {3, 4}};
    int n = twice(*m.begin());
    printf("%d %d\n", n, m[1]);
}

//# auto_return: fast
auto pop(std::map<int, std::string>& m) {
    auto it = m.begin();
    return *it;
}
int main() {
    std::map<int, std::string> m{{1, "a long string which does not fit"}, {2, "b"}};
    auto p = pop(m);
    m.erase(1);
    printf("%d %s\n", p.first, p.second.c_str());
}

//# accumulate_pair: stable
int main() {
    std::map<int, int> m{{1, 2}, {3, 4}};
    auto best = *std::max_element(m.begin(), m.end(), [](auto& a, auto& b) { return a.second < b.second; });
    m[3] = 0;
    printf("%d\n", best.second);
}

//# unordered_return_ref: fast
const std::string& get(const std::unordered_map<int, std::string>& m, int k) {
    auto it = m.find(k);
    return it->second;
}
int main() {
    std::unordered_map<int, std::string> m{{1, "a long string which does not fit"}};
    const std::string& s = get(m, 1);
    printf("%s\n", s.c_str());
}

//# unordered_ref_param: fast
void bump(int& x) { ++x; }
int main() {
    std::unordered_map<int, int> m{{1, 2}};
    auto it = m.find(1);
    bump(it->second);
    printf("%d\n", m[1]);
}

//# unordered_arrow_assign: fast
int main() {
    std::unordered_map<int, int> m{{1, 2}};
    auto it = m.find(1);
    it->second = 5;
    printf("%d\n", m[1]);
}

//# unordered_arrow_method: fast
int main() {
    std::unordered_map<int, std::vector<int>> m{{1, {}}};
    auto it = m.find(1);
    it->second.push_back(5);
    printf("%zu\n", m[1].size());
}

//# unordered_for_arrow: stable
int main() {
    std::unordered_map<int, int> m{{1, 2}, {3, 4}};
    for (auto it = m.begin(); it != m.end(); ++it) it->second *= 2;
    printf("%d\n", m[1] + m[3]);
}

//# unordered_for_each: stable
int main() {
    std::unordered_map<int, int> m{{1, 2}, {3, 4}};
    std::for_each(m.begin(), m.end(), [](auto&& p) { p.second *= 2; });
    printf("%d\n", m[1] + m[3]);
}

//# unordered_ptr_from_find: fast
struct c {
    std::unordered_map<int, std::string> m;
    const std::string* find(int k) const {
        auto it = m.find(k);
        return it == m.end() ? nullptr : &it->second;
    }
};
int main() {
    c x;
    x.m[1] = "a long string which does not fit";
    auto* p = x.find(1);
    printf("%s\n", p->c_str());
}

//# unordered_cstr: fast
int main() {
    std::unordered_map<int, std::string> m{{1, "small"}};
    const char* p = m.find(1)->second.c_str();
    printf("%s\n", p);
}

//# cstr: stable
int main() {
    std::map<int, std::string> m;
    m[1] = "small";
    const char* p = m[1].c_str();
    for (int i = 100; i < 3000; ++i) m[i] = "x";
    printf("%s\n", p);
}

//# array_data: stable
int main() {
    std::map<int, std::array<int, 4>> m;
    m[1] = {1, 2, 3, 4};
    int* p = m[1].data();
    m[2];
    for (int i = 100; i < 3000; ++i) m[i] = {};
    printf("%d\n", p[2]);
}

//# span_array: stable
int main() {
    std::map<int, std::array<int, 4>> m;
    m[1] = {1, 2, 3, 4};
    std::span<int> p(m[1]);
    for (int i = 100; i < 3000; ++i) m[i] = {};
    printf("%d\n", p[2]);
}

//# move_keeps_refs: stable, fast
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    std::map<int, long> n = std::move(m);
    m.clear();
    a = 8;
    printf("%ld\n", n[1]);
}

//# self_insert: fast
int main() {
    std::set<std::string> s{"hello world hello world hello"};
    for (int i = 0; i < 500; ++i) s.insert(*s.begin() + std::to_string(i));
    s.erase(*s.begin());
    printf("%zu %s\n", s.size(), s.begin()->c_str());
}

//# end_cached: fast
int main() {
    std::set<int> s{1, 2, 3};
    auto e = s.end();
    int n = 0;
    for (auto it = s.begin(); it != e; ++it) {
        if (*it < 500) s.insert(*it + 3);
        ++n;
    }
    printf("%d %zu\n", n, s.size());
}

//# map_ref_in_member_ptr_later: check
struct w {
    std::map<int, long>* m = nullptr;
    void grow() { fill(*m); }
};
int main() {
    std::map<int, long> m;
    w x;
    x.m = &m;
    long& a = m[1];
    a = 7;
    x.grow();
    printf("%ld\n", a);
}

//# containers_in_vector_of_ptr: check
int main() {
    std::map<int, long> m;
    std::vector<std::map<int, long>*> all;
    all.push_back(&m);
    long& a = m[1];
    a = 7;
    for (auto* x : all) fill(*x);
    printf("%ld\n", a);
}

//# container_refwrap: stable
int main() {
    std::map<int, long> m;
    std::reference_wrapper<std::map<int, long>> r = m;
    long& a = m[1];
    a = 7;
    fill(r.get());
    printf("%ld\n", a);
}

//# container_lambda_capture_ptr: check
int main() {
    std::map<int, long> m;
    auto grow = [p = &m] { fill(*p); };
    long& a = m[1];
    a = 7;
    grow();
    printf("%ld\n", a);
}

//# container_lambda_capture_refinit: stable
int main() {
    std::map<int, long> m;
    auto grow = [&r = m] { fill(r); };
    long& a = m[1];
    a = 7;
    grow();
    printf("%ld\n", a);
}

//# returned_lambda: check
auto grower(std::map<int, long>& m) {
    return [&m] { fill(m); };
}
int main() {
    std::map<int, long> m;
    auto g = grower(m);
    long& a = m[1];
    a = 7;
    g();
    printf("%ld\n", a);
}

//# pair_of_ptr: stable
int main() {
    std::map<int, long> m;
    auto p = std::make_pair(&m[1], 3);
    *p.first = 7;
    fill(m);
    printf("%ld\n", *p.first);
}

//# struct_ptr: stable
struct h {
    long* p;
    int n;
};
int main() {
    std::map<int, long> m;
    h x{&m[1], 1};
    *x.p = 7;
    fill(m);
    printf("%ld\n", *x.p);
}

//# designated_later: stable
struct h {
    long* p;
    int n;
};
int main() {
    std::map<int, long> m;
    h x{};
    x.p = &m[1];
    *x.p = 7;
    fill(m);
    printf("%ld\n", *x.p);
}

//# out_param: check
void find(std::map<int, long>& m, long*& out) { out = &m[1]; }
int main() {
    std::map<int, long> m;
    long* p;
    find(m, p);
    *p = 7;
    fill(m);
    printf("%ld\n", *p);
}

//# out_param_ptr: check
bool find(std::map<int, long>& m, long** out) {
    *out = &m[1];
    return true;
}
int main() {
    std::map<int, long> m;
    long* p;
    if (find(m, &p)) *p = 7;
    fill(m);
    printf("%ld\n", *p);
}

//# out_param_vector: check
void collect(std::map<int, long>& m, std::vector<long*>& out) {
    for (auto& [k, v] : m) out.push_back(&v);
}
int main() {
    std::map<int, long> m{{1, 7}};
    std::vector<long*> v;
    collect(m, v);
    fill(m);
    printf("%ld\n", *v[0]);
}

//# out_param_struct: check
struct res {
    long* p = nullptr;
};
void find(std::map<int, long>& m, res& r) { r.p = &m[1]; }
int main() {
    std::map<int, long> m;
    res r;
    find(m, r);
    *r.p = 7;
    fill(m);
    printf("%ld\n", *r.p);
}

//# setter: check
struct res {
    long* p = nullptr;
    void set(long& x) { p = &x; }
};
int main() {
    std::map<int, long> m;
    res r;
    r.set(m[1]);
    *r.p = 7;
    fill(m);
    printf("%ld\n", *r.p);
}

//# nested_struct_ptr_heap: stable
struct res {
    long* p = nullptr;
};
int main() {
    std::map<int, long> m;
    auto r = std::make_unique<res>();
    r->p = &m[1];
    *r->p = 7;
    fill(m);
    printf("%ld\n", *r->p);
}

//# array_of_ptr: stable
int main() {
    std::map<int, long> m;
    long* a[2];
    a[0] = &m[1];
    *a[0] = 7;
    fill(m);
    printf("%ld\n", *a[0]);
}

//# ternary_ref: stable
int main(int c, char**) {
    std::map<int, long> m;
    long z = 0;
    long& a = c ? m[1] : z;
    a = 7;
    fill(m);
    printf("%ld\n", a);
}

//# move_vector: stable
int main() {
    std::map<int, long> m;
    std::vector<long*> v{&m[1]};
    auto w = std::move(v);
    *w[0] = 7;
    fill(m);
    printf("%ld\n", *w[0]);
}

//# copy_algo: stable
int main() {
    std::map<int, long> m;
    std::vector<long*> v{&m[1]}, w(1);
    std::copy(v.begin(), v.end(), w.begin());
    v.clear();
    *w[0] = 7;
    fill(m);
    printf("%ld\n", *w[0]);
}

//# swap_member_vec: stable
int main() {
    std::map<int, long> m;
    std::vector<long*> v{&m[1]}, w;
    w.swap(v);
    *w[0] = 7;
    fill(m);
    printf("%ld\n", *w[0]);
}

//# resize_with: stable
int main() {
    std::map<int, long> m;
    std::vector<long*> v;
    v.resize(3, &m[1]);
    *v[0] = 7;
    fill(m);
    printf("%ld\n", *v[0]);
}

//# out_iterator_write: check
int main() {
    std::map<int, long> m;
    std::vector<long*> v;
    auto o = std::back_inserter(v);
    *o++ = &m[1];
    *v[0] = 7;
    fill(m);
    printf("%ld\n", *v[0]);
}

//# views_transform: stable
int main() {
    std::map<int, std::string> m{{1, "hi"}, {2, "yo"}};
    auto vals = m | std::views::values;
    auto it = vals.begin();
    std::string& s = *it;
    for (int i = 9; i < 900; ++i) m[i] = "q";
    printf("%s\n", s.c_str());
}

//# base_class_ptr: stable
struct B {
    virtual ~B() = default;
    virtual int f() { return 1; }
};
struct D : B {
    int x = 7;
    int f() override { return x; }
};
int main() {
    std::map<int, D> m;
    B* b = &m[1];
    for (int i = 2; i < 2000; ++i) m[i];
    printf("%d\n", b->f());
}

//# self_pointer_value: check
struct N {
    int v = 0;
    N* self = nullptr;
    N() : self(this) {}
    N(const N& o) : v(o.v), self(this) {}
    N& operator=(const N& o) {
        v = o.v;
        return *this;
    }
};
int main() {
    std::map<int, N> m;
    for (int i = 0; i < 500; ++i) m[i].v = i;
    int bad = 0;
    for (auto& [k, n] : m)
        if (n.self != &n) ++bad;
    printf("%d\n", bad);
}

//# intrusive_links: stable
struct N {
    int v = 0;
    N* next = nullptr;
};
int main() {
    std::map<int, N> m;
    N* head = nullptr;
    for (int i = 0; i < 500; ++i) {
        N& n = m[i];
        n.v = i;
        n.next = head;
        head = &n;
    }
    long s = 0;
    for (N* p = head; p; p = p->next) s += p->v;
    printf("%ld\n", s);
}

//# pointer_values_into_self: stable
int main() {
    std::unordered_map<int, std::pair<int, int*>> m;
    int* prev = nullptr;
    for (int i = 0; i < 500; ++i) {
        auto& e = m[i];
        e.first = i;
        e.second = prev;
        prev = &e.first;
    }
    long s = 0;
    for (int i = 1; i < 500; ++i) s += *m.at(i).second;
    printf("%ld\n", s);
}

//# recursion_memo: fast
long fib(std::map<int, long>& memo, int n) {
    auto [it, ins] = memo.try_emplace(n, 0);
    if (!ins) return it->second;
    it->second = n < 2 ? n : fib(memo, n - 1) + fib(memo, n - 2);
    return it->second;
}
int main() {
    std::map<int, long> m;
    printf("%ld\n", fib(m, 60));
}

//# recursion_memo_ref: stable
long fib(std::map<int, long>& memo, int n) {
    long& r = memo[n];
    if (r) return r;
    r = n < 2 ? 1 : fib(memo, n - 1) + fib(memo, n - 2);
    return r;
}
int main() {
    std::map<int, long> m;
    printf("%ld\n", fib(m, 60));
}

//# func_static_ref: check
long& slot() {
    static std::map<int, long> m;
    static long& r = m[1];
    fill(m, 10 + r);
    return r;
}
int main() {
    slot() = 2000;
    printf("%ld\n", slot());
}

//# goto_switch: stable
int main(int c, char**) {
    std::map<int, long> m;
    long* p = nullptr;
    for (int s = 0;; ++s) switch (s) {
        case 0:
            p = &m[1];
            *p = 7;
            break;
        case 1: fill(m); break;
        default: printf("%ld\n", *p); return 0;
        }
}

//# virtual_dtor_guard: stable
struct cleanup {
    std::function<void()> f;
    ~cleanup() { f(); }
};
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    {
        cleanup c{[&] { fill(m); }};
    }
    printf("%ld\n", a);
}

//# dtor_changes: check
struct cleanup {
    std::map<int, long>& m;
    ~cleanup() { fill(m); }
};
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    { cleanup c{m}; }
    printf("%ld\n", a);
}

//# conversion_op: stable
struct proxy {
    long& r;
    operator long&() const { return r; }
};
proxy get(std::map<int, long>& m) { return {m[1]}; }
int main() {
    std::map<int, long> m;
    long& a = get(m);
    a = 7;
    fill(m);
    printf("%ld\n", a);
}

//# overloaded_arrow: check
struct hnd {
    std::map<int, long>* m;
    std::map<int, long>* operator->() { return m; }
};
int main() {
    std::map<int, long> m;
    hnd h{&m};
    long& a = m[1];
    a = 7;
    for (int i = 100; i < 2000; ++i) h->emplace(i, i);
    printf("%ld\n", a);
}

//# pointer_iterator_string: stable
int main() {
    std::map<std::string, long> m;
    auto it = m.insert({"aa", 7}).first;
    const std::string& k = it->first;
    for (int i = 0; i < 2000; ++i) m[std::to_string(i)] = i;
    printf("%s\n", k.c_str());
}

//# stringstream_ptr: stable
int main() {
    std::map<int, std::ostringstream> m;
    std::ostream* o = &m[1];
    for (int i = 2; i < 900; ++i) m[i];
    *o << "hi";
    printf("%s\n", m[1].str().c_str());
}

//# tpl_ref_member_ctor: check
struct cursor {
    std::map<int, long>& m;
    long& cur;
    cursor(std::map<int, long>& x) : m(x), cur(x[1]) {}
    void go() {
        fill(m);
        cur++;
    }
};
int main() {
    std::map<int, long> m;
    cursor c(m);
    c.go();
    printf("%ld\n", m[1]);
}

//# lock_like_guard_scope: stable
struct depth {
    int& d;
    explicit depth(int& x) : d(x) { ++d; }
    ~depth() { --d; }
};
int walk(std::map<int, int>& active, int n) {
    depth g(active[n]);
    return n ? walk(active, n - 1) + 1 : 0;
}
int main() {
    std::map<int, int> a;
    walk(a, 500);
    int s = 0;
    for (auto& [k, v] : a) s += v;
    printf("%d\n", s);
}

//# recursion_static_pointer: check
void g(int n) {
    static std::map<int, long>* keep;
    std::map<int, long> m;
    if (!n) {
        fill(*keep);
        return;
    }
    keep = &m;
    long& a = m[1];
    a = 7;
    g(n - 1);
    printf("%ld\n", a);
}
int main() { g(1); }

//# recursion_param: stable
void g(int n, std::map<int, long>* up) {
    std::map<int, long> m;
    if (!n) {
        fill(*up);
        return;
    }
    long& a = m[1];
    a = 7;
    g(n - 1, &m);
    printf("%ld\n", a);
}
int main() { g(1, nullptr); }

//# recursion_param_two: stable
void g(int n, std::map<int, long>* up) {
    std::map<int, long> m;
    if (!n) {
        fill(*up);
        return;
    }
    long& a = m[1];
    a = 7;
    g(n - 1, up ? up : &m);
    printf("%ld\n", a);
}
int main() { g(2, nullptr); }

//# recursion_struct: check
struct s {
    std::map<int, long>* m;
};
void g(int n, s up) {
    std::map<int, long> m;
    if (!n) {
        fill(*up.m);
        return;
    }
    long& a = m[1];
    a = 7;
    g(n - 1, s{&m});
    printf("%ld\n", a);
}
int main() { g(1, {}); }

//# init_capture_map: stable, fast
int main() {
    auto f = [m = std::map<int, long>{}](int n) mutable -> long& {
        if (n) fill(m);
        return m[1];
    };
    long& a = f(0);
    a = 7;
    f(1);
    printf("%ld\n", a);
}

//# init_capture_ref_local: stable
int main() {
    std::map<int, long> m;
    auto f = [p = &m](int n) -> long& {
        std::map<int, long>& q = *p;
        if (n) fill(q);
        return q[1];
    };
    long& a = f(0);
    a = 7;
    f(1);
    printf("%ld\n", a);
}

//# recursion_own: fast
void g(int n) {
    std::map<int, long> m;
    if (!n) return;
    long& a = m[1];
    a = 7;
    g(n - 1);
    m[2] = 3;
    printf("%zu\n", m.size());
}
int main() { g(2); }

//# lambda_ref_capture_recursion: stable
int main() {
    std::function<void(int)> f;
    std::map<int, long> m;
    f = [&](int n) {
        long& a = m[n];
        if (n) {
            f(n - 1);
            a = 7;
        }
    };
    f(900);
    printf("%ld\n", m[5]);
}

//# thread_changes: stable
std::mutex guard;
std::map<int, long> m;
int main() {
    long& a = m[1];
    a = 7;
    std::thread t([] {
        std::lock_guard l(guard);
        fill(m);
    });
    t.join();
    printf("%ld\n", a);
}

//# thread_holds: check
std::mutex guard;
std::map<int, long> m;
void work() {
    long* a;
    {
        std::lock_guard l(guard);
        a = &m[1];
    }
    *a = 7;
}
int main() {
    std::thread t(work);
    {
        std::lock_guard l(guard);
        m[2] = 1;
    }
    t.join();
    printf("%zu\n", m.size());
}

//# async_member: check
struct pool {
    std::mutex guard;
    std::map<int, long> m;
    void grow() {
        std::lock_guard l(guard);
        fill(m);
    }
    long run() {
        long* a;
        {
            std::lock_guard l(guard);
            a = &m[1];
        }
        auto f = std::async(std::launch::async, &pool::grow, this);
        *a = 7;
        f.get();
        return *a;
    }
};
int main() {
    pool p;
    printf("%ld\n", p.run());
}

//# function_pointer: stable
std::map<int, long> m;
void grow() { fill(m); }
void other() {}
int main(int c, char**) {
    void (*f)() = c ? grow : other;
    long& a = m[1];
    a = 7;
    f();
    printf("%ld\n", a);
}

//# function_pointer_member: stable
std::map<int, long> m;
void grow() { fill(m); }
struct ops {
    void (*f)();
};
ops table[] = {{grow}};
int main() {
    long& a = m[1];
    a = 7;
    table[0].f();
    printf("%ld\n", a);
}

//# virtual_changes: stable
std::map<int, long> m;
struct B {
    virtual ~B() = default;
    virtual void run() {}
};
struct D : B {
    void run() override { fill(m); }
};
void go(B& b) {
    long& a = m[1];
    a = 7;
    b.run();
    printf("%ld\n", a);
}
int main() {
    D d;
    go(d);
}

//# unseen_gets_pointer: check
void unseen(long*);
int main() {
    std::map<int, long> m;
    unseen(&m[1]);
    fill(m);
    unseen(nullptr);
}

//# unseen_gets_map: check
void unseen(std::map<int, long>&);
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    unseen(m);
    printf("%ld\n", a);
}

//# unseen_gets_nothing: fast
void unseen();
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    unseen();
    printf("%ld\n", a);
}

//# unseen_reaches_global: check
std::map<int, long> m;
void unseen();
int main() {
    long& a = m[1];
    a = 7;
    unseen();
    printf("%ld\n", a);
}

//# void_pointer: check
void* kept;
void keep(void* p) { kept = p; }
int main() {
    std::map<int, long> m;
    keep(&m[1]);
    *static_cast<long*>(kept) = 7;
    fill(m);
    printf("%ld\n", *static_cast<long*>(kept));
}

//# as_integer: check
int main() {
    std::map<int, long> m;
    auto p = reinterpret_cast<std::uintptr_t>(&m[1]);
    fill(m);
    *reinterpret_cast<long*>(p) = 7;
    printf("%ld\n", m[1]);
}

//# map_as_void: check
void grow(void* p) { fill(*static_cast<std::map<int, long>*>(p)); }
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    grow(&m);
    printf("%ld\n", a);
}

//# memcpy_pointer: stable
int main() {
    std::map<int, long> m;
    long* p = &m[1];
    long* q;
    std::memcpy(&q, &p, sizeof p);
    *q = 7;
    fill(m);
    printf("%ld\n", *q);
}

//# union_pointer: stable
union u {
    long* p;
    unsigned long n;
};
int main() {
    std::map<int, long> m;
    u x;
    x.p = &m[1];
    *x.p = 7;
    fill(m);
    printf("%ld\n", *x.p);
}

//# variant_pointer: stable
int main() {
    std::map<int, long> m;
    std::variant<int, long*> v = &m[1];
    *std::get<1>(v) = 7;
    fill(m);
    printf("%ld\n", *std::get<1>(v));
}

//# any_pointer: stable
int main() {
    std::map<int, long> m;
    std::any v = &m[1];
    *std::any_cast<long*>(v) = 7;
    fill(m);
    printf("%ld\n", *std::any_cast<long*>(v));
}

//# map_of_pointers: stable, fast
int main() {
    std::map<int, long> m;
    std::map<int, long*> index;
    index[3] = &m[1];
    *index[3] = 7;
    fill(m);
    printf("%ld\n", *index[3]);
}

//# static_member: check
struct s {
    static std::map<int, long> m;
    static long* p;
};
std::map<int, long> s::m;
long* s::p = nullptr;
int main() {
    s::p = &s::m[1];
    *s::p = 7;
    fill(s::m);
    printf("%ld\n", *s::p);
}

//# thread_local_pointer: check
thread_local long* p;
int main() {
    std::map<int, long> m;
    p = &m[1];
    *p = 7;
    fill(m);
    printf("%ld\n", *p);
}

//# placement_new: stable
int main() {
    std::map<int, long> m;
    alignas(std::reference_wrapper<long>) char b[sizeof(std::reference_wrapper<long>)];
    auto* r = new (b) std::reference_wrapper<long>(m[1]);
    r->get() = 7;
    fill(m);
    printf("%ld\n", r->get());
}

//# shared_deleter: stable
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    {
        std::shared_ptr<int> p(new int, [&](int* x) {
            fill(m);
            delete x;
        });
    }
    printf("%ld\n", a);
}

//# element_destructor: check
std::map<int, long>* all;
struct e {
    ~e() {
        if (all) fill(*all);
    }
};
int main() {
    std::map<int, long> m;
    all = &m;
    std::vector<e> v(1);
    long& a = m[1];
    a = 7;
    v.clear();
    printf("%ld\n", a);
    all = nullptr;
}

//# comparator_changes: stable, check
std::map<int, long> m;
struct less {
    bool operator()(int a, int b) const {
        if (a == 5) fill(m);
        return a < b;
    }
};
int main() {
    long& a = m[1];
    a = 7;
    std::set<int, less> s;
    s.insert(1);
    s.insert(5);
    printf("%ld\n", a);
}

//# move_element_vector: check
struct w {
    std::map<int, long> m;
    long* p = nullptr;
};
int main() {
    std::vector<w> v(1);
    v[0].p = &v[0].m[1];
    *v[0].p = 7;
    v.resize(100);
    fill(v[0].m);
    printf("%ld\n", *v[0].p);
}

//# vector_growth: check
int main() {
    std::vector<std::map<int, long>> v(1);
    auto it = v[0].emplace(1, 7).first;
    for (int i = 0; i < 100; ++i) v.emplace_back();
    printf("%ld\n", it->second);
}

//# vector_growth_unused: fast
int main() {
    std::vector<std::map<int, long>> v(1);
    v[0].emplace(1, 7);
    for (int i = 0; i < 100; ++i) v.emplace_back();
    printf("%ld\n", v[0].begin()->second);
}

//# swap_iterators: stable, fast
int main() {
    std::map<int, long> a{{1, 7}}, b{{2, 8}};
    auto i = a.begin();
    a.swap(b);
    a.erase(2);
    printf("%ld %zu\n", i->second, a.size() + b.size());
}

//# end_iterator_swapped: stable, fast
int main() {
    std::set<int> a{1}, b{2};
    auto i = a.find(1);
    std::swap(a, b);
    b.erase(i);
    printf("%zu %zu\n", a.size(), b.size());
}

//# generator_argument_order: stable
long both(long& a, std::size_t n) { return a + long(n); }
std::size_t grow(std::map<int, long>& m) {
    fill(m);
    return 1;
}
int main() {
    std::map<int, long> m{{1, 7}};
    printf("%ld\n", both(m[1], grow(m)));
}

//# assignment_order: fast
long grow(std::map<int, long>& m) {
    fill(m);
    return 7;
}
int main() {
    std::map<int, long> m;
    std::string s;
    m[1] += grow(m);
    printf("%ld\n", m[1]);
}

//# node_handle: stable
int main() {
    std::map<int, std::string> m{{1, "hello"}};
    std::string& s = m[1];
    auto n = m.extract(1);
    s += "!";
    printf("%s\n", n.mapped().c_str());
}

//# inline_asm: check
std::map<int, long> m;
void odd(long* p) { asm volatile("" : : "r"(p) : "memory"); }
int main() {
    odd(&m[1]);
    fill(m);
    odd(nullptr);
}

//# exits: fast
std::map<int, long> m;
void last() { printf("%zu\n", m.size()); }
int main() {
    std::atexit(last);
    m[1] = 2;
    for (auto& [k, v] : m) v += k;
}

//# only_values: fast
int main() {
    std::map<std::string, int> m;
    const char* w[] = {"a", "b", "a"};
    for (auto* s : w) ++m[s];
    int n = 0;
    for (const auto& [k, v] : m) n += v;
    m.clear();
    printf("%d\n", n);
}

//# sorted_pointers_then_done: fast
int main() {
    std::map<int, long> m;
    fill(m);
    std::vector<const long*> v;
    for (auto& [k, x] : m) v.push_back(&x);
    std::sort(v.begin(), v.end(), [](auto* a, auto* b) { return *a < *b; });
    printf("%ld\n", *v[0]);
}

//# erase_loop: fast
int main() {
    std::map<int, long> m;
    fill(m);
    for (auto it = m.begin(); it != m.end();)
        if (it->second % 2) it = m.erase(it);
        else ++it;
    printf("%zu\n", m.size());
}

//# map_as_void_two: check
struct ctx {
    std::map<int, long>* m;
};
void grow(void* p) { fill(*static_cast<ctx*>(p)->m); }
int main() {
    std::map<int, long> m;
    ctx c{&m};
    long& a = m[1];
    a = 7;
    grow(&c);
    printf("%ld\n", a);
}

//# qsort_callback: stable
std::map<int, long> m;
int cmp(const void* a, const void* b) {
    if (m.size() < 99) fill(m);
    return *(const int*)a - *(const int*)b;
}
int main() {
    int v[] = {3, 1, 2};
    long& a = m[1];
    a = 7;
    std::qsort(v, 3, sizeof(int), cmp);
    printf("%ld %d\n", a, v[0]);
}

//# container_in_unique_ptr: check
struct w {
    std::unique_ptr<std::map<int, long>> m = std::make_unique<std::map<int, long>>();
    long& at(int i) { return (*m)[i]; }
};
int main() {
    w x;
    long& a = x.at(1);
    a = 7;
    fill(*x.m);
    printf("%ld\n", a);
}

//# derived_from_map: stable
struct my : std::map<int, long> {
    void grow() { fill(*this); }
};
int main() {
    my m;
    long& a = m[1];
    a = 7;
    m.grow();
    printf("%ld\n", a);
}

//# member_pointer: check, fast
struct s {
    std::map<int, long> x, y;
};
int main() {
    s v;
    auto f = &s::x;
    long& a = (v.*f)[1];
    a = 7;
    fill(v.x);
    printf("%ld\n", a);
}

//# iterator_in_member: fast
struct walk {
    std::map<int, long>& m;
    std::map<int, long>::iterator i;
    explicit walk(std::map<int, long>& x) : m(x), i(x.begin()) {}
    long next() {
        long r = i->second;
        ++i;
        return r;
    }
};
int main() {
    std::map<int, long> m;
    fill(m);
    walk w(m);
    long s = 0;
    for (int k = 0; k < 9; ++k) {
        s += w.next();
        m[-k - 1] = 0;
    }
    printf("%ld\n", s);
}

//# while_loop_carried: stable
int main() {
    std::map<int, long> m;
    long* best = nullptr;
    for (int i = 0; i < 2000; ++i) {
        long& x = m[i];
        x = i % 97;
        if (!best || x > *best) best = &x;
    }
    printf("%ld\n", *best);
}

//# structured_reference: stable
int main() {
    std::map<int, long> m{{1, 7}};
    auto& [k, v] = *m.begin();
    m[0] = 1;
    fill(m);
    v = 8;
    printf("%d %ld\n", k, m[1]);
}

//# coroutine_free_generator: fast
template<class F> void each(std::map<int, long>& m, F f) {
    for (auto& [k, v] : m) f(k, v);
}
int main() {
    std::map<int, long> m;
    fill(m, 50);
    int n = 0;
    each(m, [&](int k, long&) {
        if (!n++) m.erase(m.find(k + 1));
    });
    printf("%d\n", n);
}

//# conditional_catch_rethrow: stable
std::map<int, long> m;
struct undo {
    long& a;
    ~undo() { a = 1; }
};
void f() {
    undo u{m[1]};
    fill(m);
    throw 1;
}
int main() {
    try {
        f();
    } catch (int) {}
    printf("%ld\n", m[1]);
}

//# return_struct_with_iterator: fast
struct found {
    std::map<int, long>::iterator i;
    bool ok;
};
found look(std::map<int, long>& m, int k) {
    auto i = m.find(k);
    return {i, i != m.end()};
}
int main() {
    std::map<int, long> m{{1, 7}, {2, 9}};
    auto f = look(m, 1);
    m.erase(2);
    fill(m);
    if (f.ok) printf("%ld\n", f.i->second);
}

//# void_in_struct: check
struct ctx {
    void* p;
};
void grow(ctx c) { fill(*(std::map<int, long>*)c.p); }
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    grow({&m});
    printf("%ld\n", a);
}

//# void_struct_member: check
struct s {
    std::map<int, long> m;
};
void grow(void* p) {
    s* x = (s*)p;
    fill(x->m);
}
int main() {
    s v;
    long& a = v.m[1];
    a = 7;
    grow(&v);
    printf("%ld\n", a);
}

//# integer_map: check
void grow(std::uintptr_t p) { fill(*reinterpret_cast<std::map<int, long>*>(p)); }
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    grow((std::uintptr_t)&m);
    printf("%ld\n", a);
}

//# const_cast_map: stable
long grow(const std::map<int, long>& c) {
    fill(const_cast<std::map<int, long>&>(c));
    return 1;
}
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    grow(m);
    printf("%ld\n", a);
}

//# base_pointer: stable
struct b {
    virtual ~b() = default;
};
struct d : b {
    std::map<int, long> m;
};
void grow(b* x) { fill(static_cast<d*>(x)->m); }
int main() {
    d v;
    long& a = v.m[1];
    a = 7;
    grow(&v);
    printf("%ld\n", a);
}

//# base_dynamic: check
struct b {
    virtual ~b() = default;
};
struct d : b {
    std::map<int, long> m;
};
void grow(b& x) {
    if (auto* y = dynamic_cast<d*>(&x)) fill(y->m);
}
int main() {
    d v;
    long& a = v.m[1];
    a = 7;
    grow(v);
    printf("%ld\n", a);
}

//# union_member: check
union u {
    std::map<int, long>* m;
    void* p;
};
int main() {
    std::map<int, long> m;
    u x;
    x.p = &m;
    long& a = m[1];
    a = 7;
    fill(*x.m);
    printf("%ld\n", a);
}

//# pointer_array: check, fast
int main() {
    std::map<int, long> m, n;
    std::map<int, long>* all[] = {&n, &m};
    long& a = m[1];
    a = 7;
    for (auto* p : all) fill(*p);
    printf("%ld\n", a);
}

//# double_pointer: check
void grow(std::map<int, long>** p) { fill(**p); }
int main() {
    std::map<int, long> m;
    auto* q = &m;
    long& a = m[1];
    a = 7;
    grow(&q);
    printf("%ld\n", a);
}

//# reseated: check, fast
int main() {
    std::map<int, long> m, n;
    auto* q = &n;
    long& a = m[1];
    a = 7;
    q = &m;
    fill(*q);
    printf("%ld\n", a);
}

//# reseated_by_ref: check, fast
void seat(std::map<int, long>*& p, std::map<int, long>& m) { p = &m; }
int main() {
    std::map<int, long> m, n;
    auto* q = &n;
    long& a = m[1];
    a = 7;
    seat(q, m);
    fill(*q);
    printf("%ld\n", a);
}

//# tuple_of_ref: check
void grow(std::tuple<std::map<int, long>&, int> t) { fill(std::get<0>(t)); }
int main() {
    std::map<int, long> m;
    long& a = m[1];
    a = 7;
    grow({m, 0});
    printf("%ld\n", a);
}

//# std_bind: stable
void grow(std::map<int, long>& m) { fill(m); }
int main() {
    std::map<int, long> m;
    auto f = std::bind(grow, std::ref(m));
    long& a = m[1];
    a = 7;
    f();
    printf("%ld\n", a);
}

//# std_bind_copy: stable
void grow(std::map<int, long>& m) { fill(m); }
int main() {
    std::map<int, long> m;
    auto f = std::bind(grow, m);
    long& a = m[1];
    a = 7;
    f();
    printf("%ld\n", a);
}

//# invoke: check
struct s {
    std::map<int, long> m;
    void grow() { fill(m); }
};
int main() {
    s v;
    long& a = v.m[1];
    a = 7;
    std::invoke(&s::grow, v);
    printf("%ld\n", a);
}

//# invoke_field: check
struct s {
    std::map<int, long> m;
};
int main() {
    s v;
    long& a = v.m[1];
    a = 7;
    fill(std::invoke(&s::m, v));
    printf("%ld\n", a);
}

//# seat_double: check, fast
void seat(std::map<int, long>** p, std::map<int, long>& m) { *p = &m; }
int main() {
    std::map<int, long> m, n;
    auto* q = &n;
    long& a = m[1];
    a = 7;
    seat(&q, m);
    fill(*q);
    printf("%ld\n", a);
}

//# seat_local_ref: check, fast
int main() {
    std::map<int, long> m, n;
    auto* q = &n;
    auto*& r = q;
    long& a = m[1];
    a = 7;
    r = &m;
    fill(*q);
    printf("%ld\n", a);
}

//# seat_capture: check, fast
int main() {
    std::map<int, long> m, n;
    auto* q = &n;
    auto f = [&] { q = &m; };
    long& a = m[1];
    a = 7;
    f();
    fill(*q);
    printf("%ld\n", a);
}

//# seat_member: check, fast
struct s {
    std::map<int, long>* q;
    void set(std::map<int, long>& m) { q = &m; }
};
int main() {
    std::map<int, long> m, n;
    s x{&n};
    long& a = m[1];
    a = 7;
    x.set(m);
    fill(*x.q);
    printf("%ld\n", a);
}

//# seat_swap: check, fast
int main() {
    std::map<int, long> m, n;
    auto* q = &n;
    auto* w = &m;
    std::swap(q, w);
    long& a = m[1];
    a = 7;
    fill(*q);
    printf("%ld\n", a);
}

//# seat_exchange: check, fast
int main() {
    std::map<int, long> m, n;
    auto* q = &n;
    std::exchange(q, &m);
    long& a = m[1];
    a = 7;
    fill(*q);
    printf("%ld\n", a);
}

//# seat_memcpy: check, fast
int main() {
    std::map<int, long> m, n;
    auto* q = &n;
    auto* w = &m;
    std::memcpy(&q, &w, sizeof q);
    long& a = m[1];
    a = 7;
    fill(*q);
    printf("%ld\n", a);
}

//# seat_bindings: check, fast
int main() {
    std::map<int, long> m, n;
    std::pair p{&n, 1};
    auto& [q, i] = p;
    q = &m;
    long& a = m[1];
    a = 7;
    fill(*p.first);
    printf("%ld\n", a);
}

//# seat_foreach: check, fast
int main() {
    std::map<int, long> m, n;
    std::map<int, long>* q[2] = {&n, &n};
    for (auto*& x : q) x = &m;
    long& a = m[1];
    a = 7;
    fill(*q[0]);
    printf("%ld\n", a);
}

//# seat_struct_copy: check, fast
struct s {
    std::map<int, long>* q;
};
int main() {
    std::map<int, long> m, n;
    s x{&n}, y{&m};
    x = y;
    long& a = m[1];
    a = 7;
    fill(*x.q);
    printf("%ld\n", a);
}

//# pointer_arithmetic: check
int main() {
    std::map<int, long> m[2];
    auto* q = m;
    ++q;
    long& a = m[1][1];
    a = 7;
    fill(*q);
    printf("%ld\n", a);
}

//# function_in_vector: stable
std::map<int, long> m;
void grow() { fill(m); }
int main() {
    std::vector<void (*)()> v;
    v.push_back(grow);
    long& a = m[1];
    a = 7;
    v[0]();
    printf("%ld\n", a);
}

//# function_in_pair: stable
std::map<int, long> m;
void grow() { fill(m); }
int main() {
    auto p = std::make_pair(grow, 1);
    long& a = m[1];
    a = 7;
    p.first();
    printf("%ld\n", a);
}

//# function_in_optional: stable
std::map<int, long> m;
void grow() { fill(m); }
int main() {
    std::optional<void (*)()> p;
    p = grow;
    long& a = m[1];
    a = 7;
    (*p)();
    printf("%ld\n", a);
}

//# function_exchanged: stable
std::map<int, long> m;
void grow() { fill(m); }
int main() {
    void (*p)() = nullptr;
    std::exchange(p, grow);
    long& a = m[1];
    a = 7;
    p();
    printf("%ld\n", a);
}

//# member_function_pointer: stable
struct s {
    std::map<int, long> m;
    void grow() { fill(m); }
};
int main() {
    s v;
    auto f = &s::grow;
    long& a = v.m[1];
    a = 7;
    (v.*f)();
    printf("%ld\n", a);
}

//# mem_fn: check
struct s {
    std::map<int, long> m;
    void grow() { fill(m); }
};
int main() {
    s v;
    auto f = std::mem_fn(&s::grow);
    long& a = v.m[1];
    a = 7;
    f(v);
    printf("%ld\n", a);
}

//# lambda_in_bind: stable
int main() {
    std::map<int, long> m;
    auto f = std::bind([&](int) { fill(m); }, 1);
    long& a = m[1];
    a = 7;
    f();
    printf("%ld\n", a);
}

//# lambda_in_vector: stable
int main() {
    std::map<int, long> m;
    std::vector<std::function<void()>> v;
    v.push_back([&] { fill(m); });
    long& a = m[1];
    a = 7;
    v[0]();
    printf("%ld\n", a);
}

//# captureless_lambda: stable
std::map<int, long> m;
int main() {
    void (*f)() = +[] { fill(m); };
    long& a = m[1];
    a = 7;
    f();
    printf("%ld\n", a);
}

//# struct_of_functions: stable
std::map<int, long> m;
struct ops {
    void (*open)();
    void (*grow)();
};
void grow() { fill(m); }
void run(const ops& o) {
    long& a = m[1];
    a = 7;
    o.grow();
    printf("%ld\n", a);
}
int main() {
    ops o{nullptr, grow};
    run(o);
}

//# reference_in_loop: check
int main() {
    std::vector<std::map<int, long>> v(3);
    std::map<int, long>* last = nullptr;
    long* p = nullptr;
    for (auto& m : v) {
        if (last) fill(*last);
        if (p) printf("%ld\n", *p);
        p = &m[1];
        *p = 7;
        last = &m;
    }
}

//# conditional_pointer: stable, fast
int main(int c, char**) {
    std::map<int, long> m, n;
    auto& r = c ? m : n;
    long& a = m[1];
    a = 7;
    fill(r);
    printf("%ld\n", a);
}

//# iterator_of_containers: check
int main() {
    std::vector<std::map<int, long>> v(3);
    auto i = v.begin();
    long& a = v[1][1];
    a = 7;
    ++i;
    fill(*i);
    printf("%ld\n", a);
}

//# map_of_maps: fast, check
int main() {
    std::map<int, std::map<int, long>> v;
    long& a = v[1][1];
    a = 7;
    for (int i = 2; i < 900; ++i) v[i][1] = 2;
    printf("%ld\n", a);
}

//# map_of_vectors: fast
int main() {
    std::map<int, std::vector<long>> v;
    long& a = v[1].emplace_back(7);
    for (int i = 2; i < 900; ++i) v[i].push_back(2);
    printf("%ld\n", a);
}

//# map_of_unique: fast
struct item {
    long n = 7;
};
int main() {
    std::map<int, std::unique_ptr<item>> v;
    v[1] = std::make_unique<item>();
    item* a = v[1].get();
    for (int i = 2; i < 900; ++i) v[i] = std::make_unique<item>();
    printf("%ld\n", a->n);
}

//# ctad_vector: fast
int main() {
    std::map<int, int> m{{1, 2}, {3, 4}};
    std::vector v(m.begin(), m.end());
    m.clear();
    m[1] = 9;
    m[3] = 9;
    printf("%d\n", v[0].second + v[1].second);
}

//# const_drop_overload: fast
int f(const ::std::map<int, int>&) { return 1; }
int f(::std::map<int, int>&&) { return 2; }
int main() {
    ::std::map<int, int> m;
    printf("%d\n", f(m));
}

//# stable_trait: fast
template<class T> struct is_map : std::false_type {};
template<class K, class V> struct is_map<std::map<K, V>> : std::true_type {};
template<class T> void dump(const T& t) {
    if constexpr (is_map<T>::value) printf("map of %zu\n", t.size());
    else printf("other\n");
}
int main() {
    std::map<int, int> m{{1, 2}};
    dump(m);
}

//# set_ref_kept: check, fast
struct holder {
    const int* p = nullptr;
    void set(const int& x) { p = &x; }
};
int main() {
    std::set<int> s{3, 5};
    holder h;
    h.set(*s.begin());
    std::set<int> other{7, 8, 9};
    printf("%d %zu\n", *h.p, other.size());
}

//# set_ref_max: check, fast
int main() {
    std::set<int> s{3, 5};
    const int& x = std::max(*s.begin(), *s.find(5));
    std::set<int> other{7, 8, 9};
    printf("%d %zu\n", x, other.size());
}

//# set_ref_returned: check
const int& first(const std::set<int>& s) { return *s.begin(); }
int main() {
    std::set<int> s{3, 5};
    printf("%d\n", first(s));
}

//# set_ref_through: check, fast
const int& same(const int& x) { return x; }
int main() {
    std::set<int> s{3, 5};
    const int& x = same(*s.begin());
    std::set<int> other{7, 8, 9};
    printf("%d %zu\n", x, other.size());
}

//# uset_ref_kept: fast, fast
struct holder {
    const int* p = nullptr;
    void set(const int& x) { p = &x; }
};
int main() {
    std::unordered_set<int> s{3, 5};
    holder h;
    h.set(*s.find(3));
    std::set<int> other{7, 8, 9};
    printf("%d %zu\n", *h.p, other.size());
}

//# set_ref_in_lambda: check, fast
int main() {
    std::set<int> s{3, 5};
    std::function<int()> f;
    for (const auto& x : s)
        if (x == 3) f = [&x] { return x; };
    std::set<int> other{7, 8, 9};
    printf("%d %zu\n", f(), other.size());
}

//# set_pointers: check
int main() {
    std::set<int> s{3, 5};
    std::vector<const int*> v;
    for (const auto& x : s) v.push_back(&x);
    printf("%d %d\n", *v[0], *v[1]);
}

//# set_pair_part: check
int main() {
    std::set<std::pair<int, int>> s{{3, 4}, {5, 6}};
    const int& x = s.begin()->second;
    const int* y = &s.find({5, 6})->first;
    printf("%d %d\n", x, *y);
}

//# umap_ref_kept: fast
int main() {
    std::unordered_map<int, int> s{{3, 4}};
    std::vector<const int*> v;
    for (const auto& [k, x] : s) v.push_back(&x);
    printf("%d\n", *v[0]);
}

//# map_key_kept: fast
int main() {
    std::map<int, int> s{{3, 4}};
    std::vector<const int*> v;
    for (const auto& x : s) v.push_back(&x.first);
    printf("%d\n", *v[0]);
}

//# map_pair_kept: fast
int main() {
    std::map<int, int> s{{3, 4}, {5, 6}};
    std::vector<const std::pair<const int, int>*> v;
    for (const auto& x : s) v.push_back(&x);
    printf("%d\n", v[0]->second);
}

//# map_pair_ref: stable
int sum(const std::pair<const int, int>& a, const std::pair<const int, int>& b) { return a.second + b.second; }
int main() {
    std::map<int, int> s{{3, 4}, {5, 6}};
    const std::pair<const int, int>& x = *s.begin();
    s[3] = 9;
    printf("%d %d\n", x.second, sum(*s.begin(), *s.find(5)));
}

//# map_pair_param_changes: stable
void bump(std::map<int, int>& m, const std::pair<const int, int>& a) {
    m[a.first] = 50;
    printf("%d\n", a.second);
}
int main() {
    std::map<int, int> s{{3, 4}, {5, 6}};
    bump(s, *s.begin());
}

//# map_value_type_ref: stable
int main() {
    std::map<int, int> s{{3, 4}, {5, 6}};
    for (const std::map<int, int>::value_type& x : s) {
        s[x.first] = 9;
        printf("%d\n", x.second);
    }
}

//# is_same_template: fast
template<class T> void show(const T&) {
    if constexpr (std::is_same_v<T, std::map<int, int>>) printf("map\n");
    else printf("other\n");
}
int main() {
    std::map<int, int> m{{1, 2}};
    show(m);
}

//# any_map: 
int main() {
    std::any a = std::map<int, int>{{1, 2}};
    if (auto* m = std::any_cast<std::map<int, int>>(&a)) printf("%zu\n", m->size());
    else printf("none\n");
}

//# any_map_var: fast
int main() {
    std::map<int, int> v{{1, 2}};
    std::any a = v;
    if (auto* m = std::any_cast<std::map<int, int>>(&a)) printf("%zu\n", m->size());
    else printf("none\n");
}

//# thrown_map: fast
void f() {
    std::map<int, int> v{{1, 2}};
    throw v;
}
int main() {
    try {
        f();
    } catch (const std::map<int, int>& m) { printf("%zu\n", m.size()); } catch (...) {
        printf("other\n");
    }
}

//# typeid_map: fast
template<class T> bool is(const T& x) { return typeid(x) == typeid(std::map<int, int>); }
int main() {
    std::map<int, int> v{{1, 2}};
    printf("%d\n", is(v));
}

//# void_map: fast
void add(void* p) { (*static_cast<std::map<int, int>*>(p))[3] = 1; }
int main() {
    std::map<int, int> v{{1, 2}};
    add(&v);
    printf("%zu\n", v.size());
}

//# field_deduced: stable
template<class T> struct box {
    T v;
    box(const T& x) : v(x) {}
};
int main() {
    std::map<int, int> m{{1, 2}};
    box b{*m.begin()};
    m[1] = 5;
    printf("%d\n", b.v.second);
}

//# ctad_optional: stable
int main() {
    std::map<int, int> m{{1, 2}};
    std::optional o{*m.begin()};
    m[1] = 5;
    printf("%d\n", o->second);
}

//# ctad_vector_list: fast
int main() {
    std::map<int, int> m{{1, 2}};
    std::vector v{*m.begin()};
    m[1] = 5;
    printf("%d\n", v[0].second);
}

//# pair_of_pair: fast
int main() {
    std::map<int, int> m{{1, 2}};
    auto p = std::make_pair(*m.begin(), 1);
    m[1] = 5;
    printf("%d\n", p.first.second);
}

//# loop_copy_optional: fast
int main() {
    std::map<int, int> m{{1, 2}, {2, 3}};
    std::optional<std::pair<const int, int>> o;
    for (auto& x : m)
        if (!o) o.emplace(x);
    m[1] = 5;
    printf("%d\n", o->second);
}

//# loop_make_tuple: fast
int main() {
    std::map<int, int> m{{1, 2}, {2, 3}};
    for (auto& x : m) {
        auto t = std::make_tuple(x);
        m[1] = 5;
        m[2] = 5;
        printf("%d\n", std::get<0>(t).second);
    }
}

//# loop_copy_auto: fast
int main() {
    std::map<int, int> m{{1, 2}, {2, 3}};
    for (auto& x : m) {
        auto y = x;
        m[1] = 5;
        m[2] = 5;
        printf("%d\n", y.second);
    }
}

//# loop_copy_decltype: fast
int main() {
    std::map<int, int> m{{1, 2}, {2, 3}};
    for (auto& x : m) {
        std::remove_cvref_t<decltype(x)> y = x;
        m[1] = 5;
        m[2] = 5;
        printf("%d\n", y.second);
    }
}

//# loop_copy_value_type: fast
int main() {
    std::map<int, int> m{{1, 2}, {2, 3}};
    for (auto& x : m) {
        std::map<int, int>::value_type y = x;
        m[1] = 5;
        m[2] = 5;
        printf("%d\n", y.second);
    }
}

//# loop_capture_copy: stable
int main() {
    std::map<int, int> m{{1, 2}, {2, 3}};
    std::vector<std::function<int()>> f;
    for (auto& x : m) f.push_back([x] { return x.second; });
    m[1] = 5;
    m[2] = 5;
    printf("%d\n", f[0]() + f[1]());
}

//# loop_capture_bindings: fast
int main() {
    std::map<int, int> m{{1, 2}, {2, 3}};
    std::vector<std::function<int()>> f;
    for (auto& [k, v] : m) f.push_back([v = v] { return v; });
    m[1] = 5;
    m[2] = 5;
    printf("%d\n", f[0]() + f[1]());
}

//# move_out: fast
int main() {
    std::map<int, std::string> m{{1, "a long string that does not fit"}};
    auto p = std::move(*m.begin());
    m.clear();
    printf("%s\n", p.second.c_str());
}

//# return_copy_lambda: fast
int main() {
    std::map<int, int> m{{1, 2}};
    auto f = [&] { return *m.begin(); };
    auto p = f();
    m[1] = 5;
    printf("%d\n", p.second);
}

//# max_element_copy: stable
int main() {
    std::map<int, int> m{{1, 2}, {2, 7}};
    auto p = *std::max_element(m.begin(), m.end(), [](const auto& a, const auto& b) { return a.second < b.second; });
    m[2] = 0;
    printf("%d\n", p.second);
}

//# std_max_pairs: stable
int main() {
    std::map<int, int> m{{1, 2}, {2, 7}};
    const auto& p = std::max(*m.begin(), *m.find(2));
    m[2] = 8;
    printf("%d\n", p.second);
}

//# accumulate_pairs: fast
int main() {
    std::map<int, int> m{{1, 2}, {2, 7}};
    std::vector<std::pair<int, int>> v(m.begin(), m.end());
    m[1] = 8;
    printf("%d\n", v[0].second);
}

//# unordered_loop_change: stable
int main() {
    std::unordered_map<int, int> m{{1, 2}, {2, 7}};
    for (auto& x : m) x.second = 1;
    for (auto& [k, v] : m) v += 1;
    printf("%d\n", m[1] + m[2]);
}

//# unordered_ternary: fast
int main(int c, char**) {
    std::unordered_map<int, int> m{{1, 2}, {2, 7}};
    auto& r = (c ? m.find(1) : m.find(2))->second;
    r = 9;
    printf("%d\n", m[1]);
}

//# generic_member: stable
struct put {
    template<class T> void operator()(T p) const { p.second = 0; }
};
int main() {
    std::map<int, int> m{{1, 2}, {2, 7}};
    std::for_each(m.begin(), m.end(), put());
    printf("%d\n", m[1] + m[2]);
}

//# function_of_pair: stable
int main() {
    std::map<int, int> m{{1, 2}, {2, 7}};
    std::function<void(std::pair<const int, int>)> f = [](std::pair<const int, int> p) { p.second = 0; };
    for (auto& x : m) f(x);
    printf("%d\n", m[1] + m[2]);
}

//# sizeof_name: fast
template<class... T> struct first;
template<class K, class V> struct first<std::map<K, V>> {
    using type = K;
};
template<class M> typename first<M>::type key(const M& m) { return m.begin()->first; }
int main() {
    std::map<int, int> m{{1, 2}, {2, 7}};
    printf("%d\n", key(m));
}

//# macro_type: fast
#define TABLE std::map<int, int>
int main() {
    TABLE m{{1, 2}};
    TABLE* p = &m;
    (*p)[3] = 1;
    printf("%zu\n", m.size());
}

//# hash_of_const: fast
struct key {
    int a;
    mutable int hits = 0;
    bool operator<(const key& o) const { return a < o.a; }
};
int main() {
    std::set<key> s{{1}, {2}};
    for (auto& k : s) ++k.hits;
    printf("%d\n", s.begin()->hits);
}

//# scope_static: fast
struct c {
    int next() {
        static ::std::map<int, int> m;
        return ++m[1];
    }
};
int main() {
    c x;
    x.next();
    printf("%d\n", x.next());
}

//# scope_return: fast
std::map<int, int> make() {
    std::map<int, int> m;
    m[1] = 2;
    return m;
}
int f() { return ::std::map<int, int>{{1, 5}}.size(); }
int main() { printf("%zu %d\n", make().size(), f()); }

//# scope_const: fast
int f(const ::std::map<int, int>& m) { return (int)m.size(); }
int main() {
    ::std::map<int, int> m{{1, 2}};
    printf("%d\n", f(m));
}

//# scope_else_sort: 
int main(int c, char**) {
    std::vector<int> v{3, 1, 2};
    if (c) printf("no ");
    else ::std::sort(v.begin(), v.end());
    printf("%d\n", v[0]);
}

//# scope_return_static_member: fast
struct c {
    static ::std::set<int> s;
};
::std::set<int> c::s;
int main() {
    c a, b;
    a.s.insert(1);
    printf("%zu\n", b.s.size());
}

//# trait_specialised: fast
template<class T> struct is_map : std::false_type {};
template<class K, class V> struct is_map<std::map<K, V>> : std::true_type {};
template<class T> void dump(const T& t) {
    if constexpr (is_map<T>::value) printf("map of %zu\n", t.size());
    else printf("other\n");
}
int main() {
    std::map<int, int> m{{1, 2}};
    dump(m);
}

//# overload_template: fast
template<class T> void dump(const T&) { printf("other\n"); }
template<class K, class V> void dump(const std::map<K, V>& m) { printf("map of %zu\n", m.size()); }
int main() {
    std::map<int, int> m{{1, 2}};
    dump(m);
}

//# overload_plain: fast
template<class T> void dump(const T&) { printf("other\n"); }
void dump(const std::set<int>& m) { printf("set of %zu\n", m.size()); }
int main() {
    std::set<int> m{1};
    dump(m);
}

//# make_optional: fast
int main() {
    std::map<int, std::string> m{{1, "a long string which does not fit"}, {2, "b"}};
    auto o = std::make_optional(*m.begin());
    m.erase(1);
    printf("%s\n", o->second.c_str());
}

//# init_capture: fast
int main() {
    std::map<int, int> m{{1, 2}, {3, 4}};
    auto f = [p = *m.begin()]() mutable { return ++p.second; };
    f();
    f();
    printf("%d\n", m[1]);
}

//# ternary_copy: fast
int main(int c, char**) {
    std::map<int, int> m{{1, 2}, {3, 4}};
    auto p = c ? *m.begin() : *m.find(3);
    p.second = 9;
    printf("%d\n", m[1]);
}

//# auto_by_ref_binding: stable
int main() {
    std::map<int, int> m{{1, 2}, {3, 4}};
    int n = 0;
    for (const auto p : m) {
        m[5] = p.second;
        n += p.second;
        if (n > 50) break;
    }
    printf("%d\n", n);
}

//# at_exception: fast, fast
int main() {
    std::map<int, int> m;
    try {
        m.at(3);
    } catch (const std::out_of_range&) { printf("oor\n"); }
    std::unordered_map<int, int> u;
    try {
        u.at(3);
    } catch (const std::out_of_range&) { printf("oor\n"); }
}

//# const_ref_first: check
int main() {
    std::set<std::pair<int, int>> s{{1, 2}, {3, 4}};
    const int& x = s.begin()->first;
    s.insert({0, 0});
    printf("%d\n", x);
}

//# erase_loop_by_value: stable
int main() {
    std::map<int, int> m;
    for (int i = 0; i < 200; ++i) m[i] = i;
    for (auto it = m.begin(); it != m.end();) {
        auto e = *it;
        it = m.erase(it);
        if (e.second % 50 == 0) printf("%d ", e.second);
    }
}

//# lambda_param_erase: fast
int main() {
    std::map<int, std::string> m{{1, "a long string which does not fit"}, {2, "b"}};
    auto show = [&](auto p) {
        m.erase(p.first);
        printf("%s\n", p.second.c_str());
    };
    show(*m.begin());
}

//# tpl_container_rangefor: fast --pick
template<class C> void show(const C& c) {
    for (auto& x : c) printf("%d ", x);
}
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert((i * 37) % 101);
    show(s);
}

//# generic_lambda_rangefor: fast --pick
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert((i * 37) % 101);
    auto show = [](const auto& c) {
        for (auto& x : c) printf("%d ", x);
    };
    show(s);
}

//# tpl_iterators: fast --pick
template<class I> void show(I b, I e) {
    for (; b != e; ++b) printf("%d ", *b);
}
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert((i * 37) % 101);
    show(s.find(0), s.end());
}

//# tpl_one_iterator: fast --pick
template<class I> int after(I b) { return *++b; }
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert((i * 37) % 101);
    printf("%d\n", after(s.find(0)));
}

//# erase_returns_next: fast --pick
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert((i * 37) % 101);
    auto n = s.erase(s.find(0));
    if (n != s.end()) printf("%d\n", *n);
}

//# ranges_next: fast --pick
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert((i * 37) % 101);
    auto n = std::ranges::next(s.find(0));
    printf("%d\n", *n);
}

//# ranges_begin: fast --pick
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert((i * 37) % 101);
    printf("%d\n", *std::ranges::begin(s));
}

//# std_begin: fast --pick
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert((i * 37) % 101);
    printf("%d\n", *std::begin(s));
}

//# ranges_for_each: fast --pick
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert((i * 37) % 101);
    std::ranges::for_each(s, [](int x) { printf("%d ", x); });
}

//# rangefor_pointer: fast --pick
int main() {
    std::set<int> s;
    auto* p = &s;
    for (int i = 0; i < 40; ++i) p->insert((i * 37) % 101);
    for (int x : *p) printf("%d ", x);
}

//# rangefor_views: fast --pick
int main() {
    std::map<int, int> s;
    for (int i = 0; i < 40; ++i) s[(i * 37) % 101] = i;
    for (int x : s | std::views::keys) printf("%d ", x);
}

//# rangefor_function: fast --pick
struct g {
    std::set<int> s;
    const std::set<int>& all() const { return s; }
};
int main() {
    g x;
    for (int i = 0; i < 40; ++i) x.s.insert((i * 37) % 101);
    for (int v : x.all()) printf("%d ", v);
}

//# rangefor_auto_function: fast --pick
struct g {
    std::set<int> s;
    const auto& all() const { return s; }
};
int main() {
    g x;
    for (int i = 0; i < 40; ++i) x.s.insert((i * 37) % 101);
    for (int v : x.all()) printf("%d ", v);
}

//# rangefor_nested: fast --pick
int main() {
    std::vector<std::set<int>> x(1);
    for (int i = 0; i < 40; ++i) x[0].insert((i * 37) % 101);
    for (auto& s : x)
        for (int v : s) printf("%d ", v);
}

//# rangefor_smartptr: fast --pick
int main() {
    auto x = std::make_unique<std::set<int>>();
    for (int i = 0; i < 40; ++i) x->insert((i * 37) % 101);
    for (int v : *x) printf("%d ", v);
}

//# rangefor_sub_struct: fast --pick
struct A {
    std::set<int> s;
};
template<class T> struct box {
    T v;
    void show() {
        for (int x : v.s) printf("%d ", x);
    }
};
int main() {
    box<A> b;
    for (int i = 0; i < 40; ++i) b.v.s.insert((i * 37) % 101);
    b.show();
}

//# adl_begin_tpl: fast --pick
template<class C> int front(const C& c) { return *c.begin(); }
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert(200 - (i * 37) % 101);
    printf("%d\n", front(s));
}

//# tpl_member_type: fast, fast --pick
template<class C> struct wrap {
    C c;
    void show() {
        for (auto& x : c) printf("%d ", x);
    }
};
int main() {
    wrap<std::set<int>> w;
    for (int i = 0; i < 40; ++i) w.c.insert((i * 37) % 101);
    w.show();
}

//# assign_range: fast --pick
int main() {
    std::set<int> s;
    for (int i = 0; i < 40; ++i) s.insert((i * 37) % 101);
    std::vector<int> v;
    v.assign(s.find(0), s.end());
    for (int x : v) printf("%d ", x);
}

//# signal_changes: stable
std::map<int, long> m;
void on(int) { fill(m); }
int main() {
    std::signal(SIGUSR1, on);
    auto it = m.emplace(1, 2).first;
    std::raise(SIGUSR1);
    printf("%zu\n", m.size());
    (void)it;
    long& a = m[1];
    std::raise(SIGUSR1);
    printf("%ld\n", a);
}

//# char_buffer: check
struct s {
    std::map<int, long> m;
};
int main() {
    alignas(s) char b[sizeof(s)];
    s* p = new (b) s;
    long& a = p->m[1];
    a = 7;
    fill(reinterpret_cast<s*>(b)->m);
    printf("%ld\n", a);
    p->~s();
}

//# okresize: fast, fast
template<class T> bool ok_resize(std::vector<T>& v, int n, T value = T{}) {
    v.resize(n, value);
    return true;
}
int main() {
    std::vector<std::set<int>> all;
    ok_resize(all, 3);
    all[1].insert(2);
    printf("%zu\n", all[1].size());
}

//# raw_memory: fast
struct raw_delete {
    template<class T> void operator()(T* p) const { ::operator delete(p); }
};
int main() {
    using numbers = std::set<int>;
    std::unique_ptr<numbers, raw_delete> p((numbers*)::operator new(sizeof(numbers)));
    new (p.get()) numbers();
    p->insert(3);
    printf("%zu\n", p->size());
    p->clear();
}

//# vector_of_sets_overload: fast
template<class T> void show(const std::vector<std::set<T>>& v) { printf("%zu\n", v.size()); }
template<class T> void show(const T&) { printf("other\n"); }
int main() {
    std::vector<std::set<int>> all(3);
    all[0].insert(2);
    show(all);
}

//# loop_in_growing_table: stable, fast
int main() {
    std::unordered_map<int, std::unordered_set<int>> m;
    for (int i = 0; i < 5; ++i) m[1].insert(i);
    long s = 0;
    for (int x : m[1]) {
        m[x + 10] = {};
        s += x;
    }
    printf("%ld\n", s);
}

//# loop_in_growing_map: stable, check
int main() {
    std::map<int, std::unordered_map<int, long>> m;
    for (int i = 0; i < 5; ++i) m[1][i] = i;
    long s = 0;
    for (const auto& [k, v] : m[1]) {
        m[k + 10][k] = v;
        s += v;
    }
    printf("%ld\n", s);
}

//# iterator_of_moved_table: stable, fast
int main() {
    std::unordered_set<int> a{1, 2, 3};
    auto it = a.find(2);
    auto b = std::move(a);
    printf("%d %zu\n", *it, b.size());
}

//# iterator_in_vector_of_tables: check
int main() {
    std::vector<std::unordered_set<int>> all(1);
    all[0].insert(2);
    auto it = all[0].begin();
    all.resize(100);
    printf("%d\n", *it);
}

//# sized_delete: fast
int main() {
    std::set<int> s{1, 2};
    void* p = ::operator new(64, std::align_val_t{64});
    ::operator delete(p, std::size_t{64}, std::align_val_t{64});
    printf("%zu\n", s.size());
}

//# handler_adds_handler: stable
int main() {
    std::map<int, std::function<void()>> m;
    int n = 0;
    int* pn = &n;
    m[1] = [&m, pn] {
        for (int i = 100; i < 900; ++i)
            m[i] = [] {};
        *pn = m.size();
    };
    m[1]();
    printf("%d\n", n);
}

//# handler_find: check
struct bus {
    std::map<int, std::function<void(int)>> h;
    void on(int k, std::function<void(int)> f) { h[k] = std::move(f); }
    void fire(int k) {
        auto it = h.find(k);
        if (it != h.end())
            it->second(k);
    }
};
int main() {
    bus b;
    int n = 0;
    b.on(1, [&b, &n](int k) {
        for (int i = 100; i < 900; ++i)
            b.on(i, [](int) {});
        n += k;
    });
    b.fire(1);
    printf("%d\n", n);
}

//# handler_loop: check
struct bus {
    std::unordered_map<int, std::function<void(int)>> h;
    void on(int k, std::function<void(int)> f) { h[k] = std::move(f); }
    void fire(int k) { h.at(k)(k); }
};
int main() {
    bus b;
    int n = 0;
    b.on(1, [&b, &n](int k) {
        for (int i = 100; i < 900; ++i)
            b.on(i, [](int) {});
        n += k;
    });
    b.fire(1);
    printf("%d\n", n);
}

//# self_pointer_default: check
struct ent {
    long v = 3;
    long* p = &v;
};
int main() {
    std::map<int, ent> m;
    m[1];
    for (int i = 100; i < 900; ++i)
        m[i];
    m[1].v = 9;
    printf("%ld\n", *m[1].p);
}

//# bitset_ref: stable
int main() {
    std::map<int, std::bitset<64>> m;
    auto r = m[1][3];
    for (int i = 100; i < 900; ++i)
        m[i];
    r = true;
    printf("%d\n", (int)m[1][3]);
}

//# atomic_ref_in: stable
int main() {
    std::map<int, long> m;
    std::atomic_ref<long> r(m[1]);
    fill(m);
    r = 4;
    printf("%ld\n", m[1]);
}

//# strtok_in: check
struct b {
    char t[16];
};
int main() {
    std::map<int, b> m;
    std::strcpy(m[1].t, "a,b,c");
    char* p = std::strtok(m[1].t, ",");
    for (int i = 100; i < 900; ++i)
        m[i];
    p = std::strtok(nullptr, ",");
    printf("%s\n", p);
}

//# handler_unregisters_other: check
struct bus {
    std::map<int, std::function<void()>> h;
    void fire(int k) { h.find(k)->second(); }
};
int main() {
    bus b;
    int n = 0;
    for (int i = 2; i < 200; ++i)
        b.h[i] = [] {};
    b.h[150] = [&b, &n] {
        for (int i = 2; i < 120; ++i)
            b.h.erase(i);
        n += 1;
    };
    b.fire(150);
    printf("%d\n", n);
}

//# raw_ptr_alias: check
struct s {
    std::map<int, long> m;
};
int main() {
    s x;
    s* a = &x;
    s* b = a;
    long& r = a->m[1];
    r = 7;
    fill(b->m);
    printf("%ld\n", r);
}

//# value_ctor_changes_self: stable
struct v;
std::map<int, v>* gm;
struct v {
    long x;
    v();
};
int depth = 0;
v::v() : x(0) {
    if (depth++ < 300)
        (*gm)[1000 + depth];
}
int main() {
    std::map<int, v> m;
    gm = &m;
    m[1].x = 5;
    printf("%ld %zu\n", m[1].x, m.size());
}

//# elements_change_their_container: stable, stable, stable, stable, stable
void (*act)(int) = nullptr;
struct made {
    int v;
    made(int n) : v(n) { if (act && n > 0) act(n - 1); }
};
struct key {
    int v;
    key(int n);
    bool operator<(const key& o) const { return v < o.v; }
};
struct ended {
    int v = 0;
    ~ended();
};
struct hashed {
    int v = 0;
    ~hashed();
};
struct copied {
    int v = 0;
    copied() = default;
    copied(const copied& o);
};
std::map<int, made> a;
std::set<key> b;
std::map<int, ended> c;
std::unordered_map<int, hashed> d;
std::map<int, copied> e;
key::key(int n) : v(n) { if (n > 0) b.emplace(n - 1); }
ended::~ended() { if (v) c.erase(v + 1); }
hashed::~hashed() { if (v) d.erase(v + 1); }
copied::copied(const copied& o) : v(o.v) { if (v) e[v + 100].v = 1; }
int main() {
    act = [](int n) { a.try_emplace(n, n); };
    for (int i = 1; i < 4; ++i) a.try_emplace(1000 * i, 300);
    act = nullptr;
    b.emplace(300);
    for (int i = 1; i < 300; ++i) c[i].v = d[i].v = i;
    c.erase(200), d.erase(200);
    for (int i = 1; i < 300; ++i) { copied x; x.v = i; e.insert({i, x}); }
    unsigned long sum = 0;
    for (const auto& [k, v] : a) sum = sum * 7 + k + v.v;
    for (const auto& k : b) sum = sum * 7 + k.v;
    for (const auto& [k, v] : c) sum = sum * 7 + k + v.v;
    for (const auto& [k, v] : e) sum = sum * 7 + k + v.v;
    printf("%zu %zu %zu %zu %zu %lu\n", a.size(), b.size(), c.size(), d.size(), e.size(), sum);
    for (auto& [k, v] : c) v.v = 0;
    for (auto& [k, v] : d) v.v = 0;
}

//# same_reassign: check
struct s {
    std::map<int, long> m;
};
int main() {
    s x, y;
    s* a = &x;
    s* b = &y;
    long& r = a->m[1];
    r = 7;
    b = a;
    fill(b->m);
    printf("%ld\n", r);
}

//# same_new: check
struct s {
    std::map<int, long> m;
};
int main() {
    s* a = new s;
    s* b = a;
    long& r = a->m[1];
    r = 7;
    fill(b->m);
    printf("%ld\n", r);
    delete a;
}

//# same_inline_loop: check
struct s {
    std::map<int, long> m;
};
int main() {
    s x;
    s* a = &x;
    s* b = a;
    long& r = a->m[1];
    r = 7;
    for (int i = 9; i < 900; ++i)
        b->m[i] = i;
    printf("%ld\n", r);
}

//# same_from_get: check
struct s {
    std::map<int, long> m;
};
int main() {
    auto u = std::make_unique<s>();
    s* a = u.get();
    s* b = u.get();
    long& r = a->m[1];
    r = 7;
    for (int i = 9; i < 900; ++i)
        b->m[i] = i;
    printf("%ld\n", r);
}

//# same_same_scope_shadow: check
struct s {
    std::map<int, long> m;
};
int main() {
    s x;
    long* r;
    {
        s* a = &x;
        r = &a->m[1];
    }
    {
        s* a = &x;
        for (int i = 9; i < 900; ++i)
            a->m[i] = i;
    }
    *r = 7;
    printf("%ld\n", x.m[1]);
}

//# up_two_owners: check
struct s {
    std::map<int, long> m;
};
int main() {
    s x;
    s* a = &x;
    auto* b = &x;
    long& r = a->m[1];
    r = 7;
    for (int i = 9; i < 900; ++i)
        b->m[i] = i;
    printf("%ld\n", r);
}

//# find_node_twice: check
struct n {
    int id;
    std::map<int, long> e;
    n* next;
};
n* find(n* h, int id) {
    for (; h; h = h->next)
        if (h->id == id)
            return h;
    return nullptr;
}
int main() {
    n z{2, {}, nullptr}, y{1, {}, &z};
    n* a = find(&y, 1);
    n* b = find(&y, 1);
    long& r = a->e[1];
    r = 7;
    for (int i = 9; i < 900; ++i)
        b->e[i] = i;
    printf("%ld\n", r);
}

//# it_two_maps: check
struct s {
    std::unordered_map<std::string, int> m;
};
int main() {
    s x;
    s* p = &x;
    s* q = p;
    int& r = p->m["a"];
    for (int i = 0; i < 999; ++i)
        q->m[std::to_string(i)];
    r = 3;
    printf("%d\n", x.m["a"]);
}

//# set_ptr: check
struct s {
    std::set<std::string> m;
};
int main() {
    s x;
    s* p = &x;
    s* q = p;
    const std::string& r = *p->m.insert("a").first;
    for (int i = 0; i < 999; ++i)
        q->m.insert(std::to_string(i));
    printf("%s\n", r.c_str());
}

//# method_two_locals: check
struct s {
    std::map<int, long> m;
    long& at(int k) { return m[k]; }
    void grow() { fill(m); }
};
int main() {
    s x;
    s* a = &x;
    s* b = &x;
    long& r = a->at(1);
    b->grow();
    r = 7;
    printf("%ld\n", x.m[1]);
}

//# bitset_ref_unordered_member: stable
struct flags {
    std::bitset<8> b;
    auto at(int i) { return b[i]; }
};
int main() {
    std::unordered_map<int, flags> m;
    auto r = m[1].at(2);
    for (int i = 9; i < 99; ++i)
        m[i];
    r = true;
    printf("%s\n", m[1].b.to_string().c_str());
}

//# strtok_unordered: check
struct b {
    char t[16];
};
int main() {
    std::unordered_map<int, b> m;
    std::strcpy(m[1].t, "a,b");
    char* p = strtok(m[1].t, ",");
    (void)p;
    for (int i = 100; i < 900; ++i)
        m[i];
    printf("%s\n", strtok(NULL, ","));
}

//# table_uno_move_out: fast
int main() {
    std::unordered_map<int, std::string> g;
    g[1] = "a";
    auto a = g.find(1);
    std::string t = std::move(a->second);
    g[1] += "x";
    printf("%s%s\n", t.c_str(), g[1].c_str());
}

//# table_uset_node_ptr: fast
struct k {
    std::shared_ptr<int> p;
    bool operator==(const k& o) const { return p == o.p; }
};
struct h {
    std::size_t operator()(const k& x) const { return std::hash<void*>{}(x.p.get()); }
};
int main() {
    std::unordered_set<k, h> s;
    s.insert({std::make_shared<int>(1)});
    *s.begin()->p = 6;
    printf("%d %ld\n", *s.begin()->p, s.begin()->p.use_count());
}

//# copy_const_pair_ref: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    const std::pair<const int, long>& r = *m.begin();
    m.at(1) = 8;
    printf("%ld\n", r.second);
}

//# copy_const_pair_loop: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    long d = 0;
    for (const std::pair<const int, long>& p : m) {
        m.at(p.first) = 9;
        d += p.second;
    }
    printf("%ld\n", d);
}

//# copy_const_pair_param: fast
std::map<int, long> m;
long f(const std::pair<const int, long>& p) {
    m.at(p.first) = 9;
    return p.second;
}
int main() {
    m[1] = 5;
    printf("%ld\n", f(*m.begin()));
}

//# copy_const_pair_return: fast
const std::pair<const int, std::string>& f(const std::pair<const int, std::string>& p) {
    return p;
}
int main() {
    std::map<int, std::string> m;
    m[1] = "a long text that is on the heap";
    const auto& r = f(*m.begin());
    printf("%s\n", r.second.c_str());
}

//# copy_value_type_ref: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    const std::map<int, long>::value_type& r = *m.begin();
    m.at(1) = 8;
    printf("%ld\n", r.second);
}

//# copy_for_each_by_value: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    long d = 0;
    std::for_each(m.begin(), m.end(), [&](std::pair<const int, long> p) {
        m.at(p.first) = 9;
        d += p.second;
    });
    printf("%ld\n", d);
}

//# copy_for_each_const_ref: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    long d = 0;
    std::for_each(m.begin(), m.end(), [&](const std::pair<const int, long>& p) {
        m.at(p.first) = 9;
        d += p.second;
    });
    printf("%ld\n", d);
}

//# copy_views_loop: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    m[2] = 6;
    long d = 0;
    for (auto t : m | std::views::drop(1)) {
        m.at(t.first) = 9;
        d += t.second;
    }
    printf("%ld\n", d);
}

//# copy_const_auto: fast
int main() {
    std::map<int, std::string> m;
    m[1] = "abc";
    for (const auto p : m) {
        m.at(1) = "x";
        printf("%s\n", p.second.c_str());
    }
}

//# copy_template_loop: fast
template <class C> long sum(const C& c) {
    long d = 0;
    for (auto x : c)
        d += x.second;
    return d;
}
int main() {
    std::map<int, long> m;
    m[1] = 5;
    std::vector<std::pair<int, long>> v{{1, 2}};
    printf("%ld\n", sum(m) + sum(v));
}

//# copy_macro_loop: fast
#define EACH(x, c) for (auto x : c)
int main() {
    std::map<int, long> m;
    m[1] = 5;
    long d = 0;
    EACH(p, m) {
        m.at(1) = 9;
        d += p.second;
    }
    printf("%ld\n", d);
}

//# table_foreach_fwd2: fast
int main() {
    std::unordered_map<int, long> m;
    m[1] = 5;
    std::for_each(m.begin(), m.end(), [](auto&& p) {
        auto& [k, v] = p;
        v = 3;
    });
    printf("%ld\n", m[1]);
}

//# table_foreach_bind: fast
void set(long& x) {
    x = 3;
}
int main() {
    std::unordered_map<int, long> m;
    m[1] = 5;
    std::for_each(m.begin(), m.end(), [](auto&& p) { set(p.second); });
    printf("%ld\n", m[1]);
}

//# table_views: fast
int main() {
    std::unordered_map<int, long> m;
    m[1] = 5;
    for (auto&& v : m | std::views::values)
        v = 3;
    printf("%ld\n", m[1]);
}

//# table_views2: fast
int main() {
    std::unordered_map<int, long> m;
    m[1] = 5;
    for (auto&& p : m | std::views::filter([](const auto& q) { return q.first == 1; }))
        p.second = 3;
    printf("%ld\n", m[1]);
}

//# table_ranges_proj: fast
int main() {
    std::unordered_map<int, long> m;
    m[1] = 5;
    std::ranges::for_each(m, [](auto&& p) { p = 3; }, [](auto&& e) -> decltype(auto) { return (e.second); });
    printf("%ld\n", m[1]);
}

//# more_views: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    for (auto&& v : m | std::views::values)
        v = 3;
    printf("%ld\n", m[1]);
}

//# more_views_ref: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    for (auto& v : m | std::views::values)
        v = 3;
    printf("%ld\n", m[1]);
}

//# more_copy: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    std::vector<std::pair<int, long>> v;
    std::copy(m.begin(), m.end(), std::back_inserter(v));
    m[1] = 8;
    printf("%ld\n", v[0].second);
}

//# more_ctad_range: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    std::vector v(m.begin(), m.end());
    m[1] = 8;
    printf("%ld\n", v[0].second);
}

//# more_struct_copy: fast
struct s {
    std::map<int, long> m;
};
int main() {
    s a;
    a.m[1] = 5;
    s b = a;
    for (auto [k, v] : b.m) {
        v = 9;
        a.m[1] = v;
    }
    printf("%ld %ld\n", a.m[1], b.m[1]);
}

//# more_two_files_like: check
namespace {
struct s {
    std::map<int, long> m;
};
} // namespace
static void grow(s* p) {
    for (int i = 9; i < 900; ++i)
        p->m[i] = i;
}
int main() {
    s a;
    s* p = &a;
    s* q = p;
    long& r = p->m[1];
    r = 5;
    grow(q);
    printf("%ld\n", r);
}

//# more_usecount: fast
int main() {
    std::unordered_map<int, std::shared_ptr<int>> m;
    m[1] = std::make_shared<int>(3);
    int n = 0;
    for (auto i = m.begin(); i != m.end();)
        if ((*i).second.use_count() == 1)
            i = m.erase(i), ++n;
        else
            ++i;
    printf("%d\n", n);
}

//# more_weak: fast
int main() {
    std::unordered_map<int, std::shared_ptr<int>> m;
    m[1] = std::make_shared<int>(3);
    std::weak_ptr<int> w = m.begin()->second;
    m.clear();
    printf("%d\n", (int)w.expired());
}

//# more_it_key_shared: fast
int main() {
    std::unordered_set<std::shared_ptr<int>> m;
    m.insert(std::make_shared<int>(3));
    auto i = m.begin();
    std::weak_ptr<int> w = *i;
    m.clear();
    printf("%d\n", (int)w.expired());
}

//# more_it_dtor: fast
struct d {
    int k;
    std::shared_ptr<int> p;
    ~d() {
        if (p.use_count() == 1)
            printf("last %d\n", k);
    }
    bool operator==(const d& o) const { return k == o.k; }
};
struct h {
    std::size_t operator()(const d& x) const { return x.k; }
};
int main() {
    std::unordered_set<d, h> m;
    m.emplace(d{1, std::make_shared<int>(1)});
    auto i = m.begin();
    m.erase(m.begin());
    printf("end\n");
}

//# callback_in_struct: stable
struct e {
    std::string name;
    std::function<void()> f;
};
int main() {
    std::map<int, e> m;
    m[1] = {"a long name that is on the heap", {}};
    m[1].f = [&m, s = std::string("a long capture that is on the heap")] {
        for (int i = 2; i < 900; ++i)
            m[i];
        printf("%s\n", s.c_str());
    };
    m[1].f();
}

//# callback_remove_if: stable
int main() {
    std::map<int, std::list<int>> m;
    m[1] = {1, 2, 3};
    m[1].remove_if([&](int x) {
        m[100 + x];
        for (int i = 200; i < 900; ++i)
            m[i];
        return x == 2;
    });
    printf("%zu\n", m[1].size());
}

//# callback_reset: stable
struct t {
    std::map<int, std::shared_ptr<t>>* m;
    int k;
    ~t() {
        if (k == 1)
            for (int i = 100; i < 900; ++i)
                (*m)[i] = nullptr;
    }
};
int main() {
    std::map<int, std::shared_ptr<t>> m;
    m[1] = std::make_shared<t>(t{&m, 0});
    m[1]->k = 1;
    m[1].reset();
    printf("%zu\n", m.size());
}

//# callback_unique_reset: stable
struct t;
std::map<int, std::unique_ptr<t>> g;
struct t {
    int k = 1;
    ~t() {
        for (int i = 100; i < 900; ++i)
            g[i];
    }
};
int main() {
    g[1] = std::make_unique<t>();
    g[1].reset();
    printf("%zu %d\n", g.size(), (int)!g[1]);
}

//# callback_assign_null: stable
struct t;
std::map<int, std::unique_ptr<t>> g;
struct t {
    int k = 1;
    ~t() {
        for (int i = 100; i < 900; ++i)
            g[i];
    }
};
int main() {
    g[1] = std::make_unique<t>();
    g[1] = nullptr;
    printf("%zu %d\n", g.size(), (int)!g[1]);
}

//# callback_optional_eq: stable
struct t;
std::map<int, std::optional<t>>* g;
struct t {
    int k = 1;
    ~t();
};
t::~t() {
    if (k == 1)
        for (int i = 100; i < 900; ++i)
            (*g)[i];
}
int main() {
    std::map<int, std::optional<t>> m;
    g = &m;
    m[1].emplace();
    m[1] = std::nullopt;
    printf("%zu %d\n", m.size(), (int)m[1].has_value());
}

//# callback_resize: check
struct t;
std::map<int, std::vector<t>>* g;
struct t {
    t();
    int k = 1;
};
t::t() {
    for (int i = 100; i < 900; ++i)
        (*g)[i];
}
int main() {
    std::map<int, std::vector<t>> m;
    g = &m;
    m[1].resize(3);
    printf("%zu %zu\n", m.size(), m[1].size());
}

//# throw_unique: stable
struct del {
    void operator()(long* p) const { *p = 3; }
};
int main() {
    std::map<int, long> m;
    try {
        std::unique_ptr<long, del> k(&m[1]);
        fill(m);
        throw 1;
    } catch (...) {}
    printf("%ld\n", m[1]);
}

//# self_base: check
struct b {
    long v = 0;
    long* p = &v;
};
struct d : b {
    int k = 0;
};
int main() {
    std::map<int, d> m;
    m[1].v = 7;
    for (int i = 2; i < 900; ++i)
        m[i];
    printf("%ld\n", *m[1].p);
}

//# self_view: check
struct b {
    char t[8] = "abc";
    std::string_view v{t};
};
int main() {
    std::map<int, b> m;
    m[1];
    for (int i = 2; i < 900; ++i)
        m[i];
    printf("%s\n", std::string(m[1].v).c_str());
}

//# self_fn: check
struct b {
    long v = 4;
    std::function<long()> f = [this] { return v; };
};
int main() {
    std::map<int, b> m;
    m[1].v = 7;
    for (int i = 2; i < 900; ++i)
        m[i];
    printf("%ld\n", m[1].f());
}

//# self_self: check
struct b {
    long v = 4;
    b* me = this;
};
int main() {
    std::map<int, b> m;
    m[1].v = 7;
    for (int i = 2; i < 900; ++i)
        m[i];
    printf("%ld\n", m[1].me->v);
}

//# self_helper: check
struct b {
    long v = 4;
    long* p = at(v);
    static long* at(long& x) { return &x; }
};
int main() {
    std::map<int, b> m;
    m[1].v = 7;
    for (int i = 2; i < 900; ++i)
        m[i];
    printf("%ld\n", *m[1].p);
}

//# self_vector_elem: check
struct b {
    long v = 4;
    long* p = &v;
};
int main() {
    std::map<int, std::array<b, 2>> m;
    m[1][0].v = 7;
    for (int i = 2; i < 900; ++i)
        m[i];
    printf("%ld\n", *m[1][0].p);
}

//# self_unordered: check
struct b {
    long v = 4;
    long* p = &v;
};
int main() {
    std::unordered_map<int, b> m;
    m[1].v = 7;
    for (int i = 2; i < 900; ++i)
        m[i];
    printf("%ld\n", *m[1].p);
}

//# proxy_tie: stable
int main() {
    std::map<int, long> m;
    int k = 0;
    auto t = std::tie(k, m[1]);
    fill(m);
    t = std::make_tuple(2, 5L);
    printf("%ld\n", m[1]);
}

//# proxy_pair_ref: stable
int main() {
    std::map<int, long> m;
    int k = 0;
    std::pair<int&, long&> t(k, m[1]);
    fill(m);
    t = std::pair<int, long>(2, 5L);
    printf("%ld\n", m[1]);
}

//# proxy_complex: stable
int main() {
    std::map<int, std::array<std::bitset<8>, 2>> m;
    auto r = m[1][1][3];
    for (int j = 100; j < 900; ++j)
        m[j];
    r = true;
    printf("%d\n", (int)m[1][1][3]);
}

//# key_address_unordered: stable, fast
int main() {
    std::map<int, long> m;
    std::unordered_map<long*, int> s;
    s[&m[1]] = 1;
    fill(m);
    *s.begin()->first = 4;
    printf("%ld\n", m[1]);
}

//# key_address_later: stable, fast
int main() {
    std::map<int, long> m;
    std::map<const long*, int> s;
    m[1] = 2;
    s[&m[1]] = 1;
    fill(m);
    printf("%zu\n", s.count(&m[1]));
}

//# key_address_member: fast, check
struct w {
    std::map<const std::string*, int> ids;
    std::map<int, std::string> names;
    void add(int k, const char* t) {
        names[k] = t;
        ids[&names[k]] = k;
    }
};
int main() {
    w x;
    for (int i = 0; i < 300; ++i)
        x.add(i, "abc");
    long d = 0;
    for (auto& [p, i] : x.ids)
        d += p->size();
    printf("%ld\n", d);
}

//# key_address_view: stable, check
int main() {
    std::map<int, std::string> m;
    m[1] = "abc";
    std::map<std::string_view, int> s;
    s[m[1]] = 1;
    for (int j = 100; j < 900; ++j)
        m[j];
    printf("%s\n", std::string(s.begin()->first).c_str());
}

//# cleanup_attr: check
static void put(long** p) {
    **p = 5;
}
int main() {
    std::map<int, long> m;
    {
        __attribute__((cleanup(put))) long* p = &m[1];
        fill(m);
    }
    printf("%ld\n", m[1]);
}

//# copy_for_temp: 
std::map<int, long> make() {
    return {{1, 5}, {2, 6}};
}
int main() {
    long d = 0;
    for (auto [k, v] : make()) {
        v += 1;
        d += v;
    }
    printf("%ld\n", d);
}

//# copy_for_nested: fast, fast, fast
int main() {
    std::map<int, std::map<int, long>> m;
    m[1][2] = 5;
    m[1][3] = 6;
    long d = 0;
    for (auto [k, in] : m) {
        in[9] = 1;
        for (auto [a, b] : in) {
            b *= 2;
            d += b;
        }
    }
    printf("%ld %zu\n", d, m[1].size());
}

//# copy_for_vector_of: fast, fast
int main() {
    std::vector<std::map<int, long>> v(2);
    v[0][1] = 5;
    for (auto m : v)
        for (auto x : m) {
            v[0][1] = 8;
            printf("%ld\n", x.second);
        }
}

//# copy_const_bind: stable
int main() {
    std::map<int, std::string> m;
    m[1] = "abc";
    for (const auto [k, v] : m) {
        m[1] = "zzz";
        printf("%s\n", v.c_str());
    }
}

//# copy_new: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    auto* x = new auto(*m.begin());
    m[1] = 8;
    printf("%ld\n", x->second);
    delete x;
}

//# copy_remove_cvref: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    std::remove_cvref_t<decltype(*m.begin())> x = *m.begin();
    m[1] = 8;
    printf("%ld\n", x.second);
}

//# copy_decay_vector: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    std::vector<std::decay_t<decltype(*m.begin())>> v;
    v.push_back(*m.begin());
    m[1] = 8;
    printf("%ld\n", v[0].second);
}

//# copy_iter_value: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    std::iter_value_t<std::map<int, long>::iterator> x = *m.begin();
    m[1] = 8;
    printf("%ld\n", x.second);
}

//# copy_iter_ref: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    std::vector<std::remove_cvref_t<std::iter_reference_t<std::map<int, long>::iterator>>> v;
    v.push_back(*m.begin());
    m[1] = 8;
    printf("%ld\n", v[0].second);
}

//# copy_traits: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    std::vector<std::iterator_traits<std::map<int, long>::iterator>::value_type> v;
    v.push_back(*m.begin());
    m[1] = 8;
    printf("%ld\n", v[0].second);
}

//# copy_decltype_m: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    decltype(m)::value_type x = *m.begin();
    m[1] = 8;
    printf("%ld\n", x.second);
}

//# copy_template_value: fast
template <class I> long f(I i) {
    auto x = *i;
    i->second = 8;
    return x.second;
}
int main() {
    std::map<int, long> m;
    m[1] = 5;
    std::vector<std::pair<int, long>> v{{1, 2}};
    printf("%ld\n", f(m.begin()) + f(v.begin()));
}

//# copy_accumulate: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    m[2] = 6;
    auto x = std::accumulate(m.begin(), m.end(), std::pair<int, long>(0, 0), [](auto a, const auto& b) {
        a.second += b.second;
        return a;
    });
    printf("%ld %ld\n", x.second, m[1]);
}

//# copy_reduce_first: fast
int main() {
    std::map<int, long> m;
    m[1] = 5;
    m[2] = 6;
    auto x = std::accumulate(std::next(m.begin()), m.end(), std::make_pair(m.begin()->first, m.begin()->second), [](auto a, const auto& b) {
        a.second += b.second;
        return a;
    });
    printf("%ld %ld\n", x.second, m[1]);
}

//# copy_multimap: fast
int main() {
    std::multimap<int, long> m;
    m.insert({1, 5});
    auto x = *m.begin();
    m.begin()->second = 8;
    for (auto [k, v] : m) {
        v = 1;
    }
    printf("%ld %ld\n", x.second, m.begin()->second);
}

//# table_foreach_fwd: fast
int main() {
    std::unordered_map<int, long> m;
    m[1] = 5;
    std::for_each(m.begin(), m.end(), [](auto&& p) { p.second = 3; });
    printf("%ld\n", m[1]);
}

//# back_inserter_kept: stable
int main() {
    std::map<int, std::string> m;
    auto out = std::back_inserter(m[1]);
    for (int i = 100; i < 900; ++i) m[i];
    *out++ = 'x';
    printf("%s\n", m[1].c_str());
}

//# front_inserter_kept: stable
int main() {
    std::map<int, std::list<int>> m;
    auto out = std::front_inserter(m[1]);
    for (int i = 100; i < 900; ++i) m[i];
    *out++ = 3;
    printf("%zu\n", m[1].size());
}

//# back_inserter_by_constructor: stable
int main() {
    std::map<int, std::vector<int>> m;
    std::back_insert_iterator<std::vector<int>> out(m[1]);
    for (int i = 100; i < 900; ++i) m[i];
    *out++ = 4;
    printf("%zu\n", m[1].size());
}

//# back_inserter_after_copy: stable
int main() {
    std::map<int, std::vector<int>> m;
    int a[] = {1, 2};
    auto out = std::copy(a, a + 2, std::back_inserter(m[1]));
    for (int i = 100; i < 900; ++i) m[i];
    std::copy(a, a + 2, out);
    printf("%zu\n", m[1].size());
}

//# back_inserter_at_once: fast
int main() {
    std::map<int, std::vector<int>> m;
    int a[] = {1, 2};
    for (int i = 0; i < 900; ++i) std::copy(a, a + 2, std::back_inserter(m[i % 50]));
    printf("%zu\n", m[1].size());
}

//# inner_element_changes_outer: check, fast
struct item {
    item();
    int k = 1;
};
std::map<int, std::map<int, item>>* outer;
item::item() {
    for (int i = 100; i < 900; ++i) (*outer)[i];
}
int main() {
    std::map<int, std::map<int, item>> m;
    outer = &m;
    m[1][2].k = 3;
    printf("%zu %d\n", m.size(), m[1][2].k);
}

//# order_by_table: check
std::vector<int> d(3000);
struct by_distance { bool operator()(int a, int b) const { return d[a] != d[b] ? d[a] < d[b] : a < b; } };
int main() {
    std::set<int, by_distance> s;
    for (int i = 0; i < 3000; ++i) d[i] = i * 7919 % 1000, s.insert(i);
    long wrong = 0;
    for (int i = 0; i < 30000; ++i) {
        const int v = i * 31 % 3000;
        wrong += s.erase(v) != 1;
        d[v] = i * 7919 % 1000;
        s.insert(v);
    }
    printf("%zu %ld\n", s.size(), wrong);
}

//# order_by_table_only_grows: check
std::vector<int> d(3000);
struct by_distance { bool operator()(int a, int b) const { return d[a] != d[b] ? d[a] < d[b] : a < b; } };
int main() {
    std::set<int, by_distance> s;
    for (int i = 0; i < 9000; ++i) {
        const int v = i * 31 % 3000;
        if (!s.contains(v)) d[v] = i * 7919 % 1000;
        s.insert(v);
    }
    printf("%zu %d\n", s.size(), *s.begin());
}

//# order_by_table_erased_by_function: fast, check
std::vector<int> d(3000);
struct by_distance { bool operator()(int a, int b) const { return d[a] != d[b] ? d[a] < d[b] : a < b; } };
template<class S> void take(S& s, int v) { s.erase(v); }
int main() {
    std::set<int> other;
    std::set<int, by_distance> s;
    for (int i = 0; i < 3000; ++i) s.insert(i), other.insert(i);
    for (int i = 0; i < 9000; ++i) {
        const int v = i * 31 % 3000;
        take(s, v), take(other, v);
        d[v] = i * 7919 % 1000;
        s.insert(v);
    }
    printf("%zu %d\n", s.size(), *s.begin());
}

//# order_by_table_swapped: check, check
std::vector<int> d(3000);
struct by_distance { bool operator()(int a, int b) const { return d[a] != d[b] ? d[a] < d[b] : a < b; } };
int main() {
    std::set<int, by_distance> a, b;
    for (int i = 0; i < 3000; ++i) a.insert(i);
    for (int i = 0; i < 3000; i += 2) a.erase(i);
    swap(a, b);
    for (int i = 0; i < 3000; i += 2) d[i] = i * 7919 % 1000, b.insert(i);
    printf("%zu %d\n", b.size(), *b.begin());
}

//# order_by_table_erase_if: check
std::vector<int> d(3000);
struct by_distance { bool operator()(int a, int b) const { return d[a] != d[b] ? d[a] < d[b] : a < b; } };
int main() {
    std::set<int, by_distance> s;
    for (int i = 0; i < 3000; ++i) s.insert(i);
    std::erase_if(s, [](int i) { return i % 2 == 0; });
    for (int i = 0; i < 3000; i += 2) d[i] = i * 7919 % 1000, s.insert(i);
    printf("%zu %d\n", s.size(), *s.begin());
}

//# order_by_table_multi_and_map: fast, check, check
std::map<int, int> rank;
struct by_rank { bool operator()(int a, int b) const { return rank.at(a) < rank.at(b); } };
int main() {
    for (int i = 0; i < 9; ++i) rank[i] = 9 - i;
    std::map<int, long, by_rank> m;
    std::multiset<int, by_rank> s;
    m[1] = m[2] = 3, s.insert(4);
    m.erase(m.end(), m.end()), s.erase(s.end(), s.end());
    printf("%d %zu\n", m.begin()->first, s.size());
}

//# order_through_pointer: check
struct node { int cost; };
struct cheaper { bool operator()(const node* a, const node* b) const { return a->cost < b->cost; } };
int main() {
    std::vector<node*> all;
    std::set<node*, cheaper> s;
    for (int i = 0; i < 2000; ++i) all.push_back(new node{i}), s.insert(all.back());
    for (int i = 0; i < 2000; i += 2) s.erase(all[i]), delete all[i];
    for (int i = 1; i < 2000; i += 2) s.erase(all[i]), all[i]->cost = -i, s.insert(all[i]);
    printf("%zu %d\n", s.size(), (*s.begin())->cost);
    for (int i = 1; i < 2000; i += 2) delete all[i];
}

//# order_through_operator: check
struct node { int cost; };
struct entry {
    node* n;
    bool operator<(const entry& o) const { return n->cost < o.n->cost; }
};
int main() {
    node a{1}, b{2};
    std::set<entry> s;
    s.insert({&a}), s.insert({&b});
    s.erase(s.end(), s.end());
    printf("%zu %d\n", s.size(), s.begin()->n->cost);
}

//# order_through_pair_of_entries: check
int offset = 0;
struct entry {
    int n;
    friend bool operator<(const entry& a, const entry& b) { return a.n + offset < b.n + offset; }
};
int main() {
    std::set<std::pair<int, entry>> s;
    s.insert({1, {2}}), s.insert({1, {1}});
    s.erase(s.end(), s.end());
    printf("%zu %d\n", s.size(), s.begin()->second.n);
}

//# order_of_views: check
int main() {
    std::string text = "one two three";
    std::set<std::string_view> s;
    for (int i = 0; i + 3 < 13; ++i) s.insert(std::string_view(text).substr(i, 3));
    s.erase(s.end(), s.end());
    printf("%zu\n", s.size());
}

//# order_with_state: check
struct towards { bool down; bool operator()(int a, int b) const { return down ? b < a : a < b; } };
int main() {
    std::set<int, towards> s(towards{true});
    s.insert(1), s.insert(2);
    s.erase(s.end(), s.end());
    printf("%d\n", *s.begin());
}

//# order_by_function_pointer: check, check
bool larger(int a, int b) { return a > b; }
int main() {
    std::set<int, bool (*)(int, int)> s(larger);
    std::set<int, std::function<bool(int, int)>> t(larger);
    s.insert(1), s.insert(2), t.insert(5);
    s.erase(s.end(), s.end()), t.erase(t.end(), t.end());
    printf("%d %d\n", *s.begin(), *t.begin());
}

//# order_by_static_local: check
int& bias() { static int b = 0; return b; }
struct biased { bool operator()(int a, int b) const { return (a ^ bias()) < (b ^ bias()); } };
int main() {
    std::set<int, biased> s;
    s.insert(1), s.insert(2);
    s.erase(s.end(), s.end());
    printf("%d\n", *s.begin());
}

//# order_by_template: check, fast
int table[9] = {5, 4, 3, 2, 1};
template<bool Table>
struct by {
    template<class T> bool operator()(const T& a, const T& b) const {
        if constexpr (Table) return table[a] < table[b];
        else return b < a;
    }
};
int main() {
    std::set<int, by<true>> s;
    std::set<int, by<false>> t;
    s.insert(1), s.insert(2), t.insert(1), t.insert(2);
    s.erase(s.end(), s.end()), t.erase(t.end(), t.end());
    printf("%d %d\n", *s.begin(), *t.begin());
}

//# order_through_shared_ptr: check, fast
struct deep { bool operator()(const std::shared_ptr<int>& a, const std::shared_ptr<int>& b) const { return *a < *b; } };
int main() {
    std::set<std::shared_ptr<int>, deep> s;
    std::set<std::shared_ptr<int>> t;
    s.insert(std::make_shared<int>(2)), s.insert(std::make_shared<int>(1)), t.insert(std::make_shared<int>(3));
    s.erase(s.end(), s.end()), t.erase(t.end(), t.end());
    printf("%d %zu\n", **s.begin(), t.size());
}

//# order_through_base: check
int table[9] = {5, 4, 3, 2, 1};
struct base { bool operator()(int a, int b) const { return table[a] < table[b]; } };
struct derived : base {};
int main() {
    std::set<int, derived> s;
    s.insert(1), s.insert(2);
    s.erase(s.end(), s.end());
    printf("%d\n", *s.begin());
}

//# order_by_c_strings: check
struct text { bool operator()(const char* a, const char* b) const { return strcmp(a, b) < 0; } };
int main() {
    std::map<const char*, int, text> m;
    m["b"] = 1, m["a"] = 2;
    m.erase(m.end(), m.end());
    printf("%d\n", m.begin()->second);
}

//# order_of_keys_alone: fast, fast, fast, fast, fast, fast, fast, fast
struct point {
    int x, y;
    std::string name;
    bool operator<(const point& o) const { return std::tie(x, y, name) < std::tie(o.x, o.y, o.name); }
};
struct whole {
    int a[2];
    std::vector<int> b;
    auto operator<=>(const whole&) const = default;
};
struct no_case {
    bool operator()(const std::string& a, const std::string& b) const {
        return std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end(), [](unsigned char x, unsigned char y) { return std::tolower(x) < std::tolower(y); });
    }
};
constexpr int weight[] = {3, 1, 2};
struct by_weight { bool operator()(int a, int b) const { return weight[a % 3] != weight[b % 3] ? weight[a % 3] < weight[b % 3] : a < b; } };
int main() {
    std::set<point> a;
    std::set<whole> b;
    std::map<std::string, int, no_case> c;
    std::set<int, by_weight> d;
    std::set<std::pair<long, int*>> e;
    std::set<std::string, std::less<>> f;
    std::set<std::tuple<int, std::string>, std::greater<>> g;
    auto last_digit = [](int x, int y) { return std::pair(x % 10, x) < std::pair(y % 10, y); };
    std::set<int, decltype(last_digit)> h(last_digit);
    a.insert({1, 2, "x"}), b.insert({{1, 2}, {3}}), c["A"] = c["a"] = 1, d.insert(4), e.insert({1, nullptr}), f.insert("x"), g.insert({1, "y"}), h.insert(12), h.insert(21);
    a.erase(a.end(), a.end()), b.erase(b.end(), b.end()), c.erase(c.end(), c.end()), d.erase(d.end(), d.end()), e.erase(e.end(), e.end()), f.erase(f.end(), f.end()), g.erase(g.end(), g.end()), h.erase(h.end(), h.end());
    printf("%zu %zu %zu %zu %zu %zu %zu %d\n", a.size(), b.size(), c.size(), d.size(), e.size(), f.size(), g.size(), *h.begin());
}

//# tuples_of_keys: check, check, check, check, fast, fast
int salt = 1;
std::function<int(int)> rank = [](int i) { return i; };
struct salted { int v; bool operator<(const salted& o) const { return v * salt < o.v * salt; } };
struct ranked {
    int v;
    std::strong_ordering operator<=>(const ranked& o) const { return rank(v) <=> rank(o.v); }
    bool operator==(const ranked&) const = default;
};
struct pointing { int* p; bool operator<(const pointing& o) const { return *p < *o.p; } };
struct tied { salted s; bool operator<(const tied& o) const { return std::tie(s) < std::tie(o.s); } };
struct plain { int v; std::strong_ordering operator<=>(const plain& o) const { return v <=> o.v; } bool operator==(const plain&) const = default; };
int main() {
    std::set<std::tuple<int, salted>> a;
    std::set<std::tuple<int, ranked>> b;
    std::set<std::tuple<pointing, int>> c;
    std::set<tied> d;
    std::set<std::tuple<int, plain>> e;
    std::set<std::tuple<std::tuple<int*, plain>, int>> f;
    int x = 1;
    a.insert({1, salted{1}}), b.insert({1, ranked{1}}), c.insert({pointing{&x}, 1}), d.insert({salted{1}}), e.insert({1, plain{1}}), f.insert({{&x, plain{1}}, 1});
    printf("%zu %zu %zu %zu %zu %zu\n", a.size(), b.size(), c.size(), d.size(), e.size(), f.size());
}

//# visits_two_variants: stable, stable, stable
std::map<int, long> m;
struct grower { template<class A, class B> void operator()(A, B) const { fill(m); } };
int main() {
    std::variant<int, long> v = 3, w = 2L;
    m[1] = 5;
    long& a = m[1];
    std::visit(grower(), v, w);
    std::map<int, long> n;
    n[1] = 6;
    long& b = std::visit([&](auto, auto) -> long& { return n[1]; }, v, w);
    fill(n);
    std::map<int, long> o;
    std::vector<long*> kept;
    o[1] = 7;
    std::visit([&](auto, auto, auto) { kept.push_back(&o[1]); }, v, w, v);
    fill(o);
    printf("%ld %ld %ld\n", a, b, *kept[0]);
}

//# variants_of_many_types: stable
std::map<int, long> m;
struct odd {
    odd() = default;
    odd(const odd&) { fill(m); }
    odd& operator=(const odd&) { return fill(m), *this; }
    bool operator==(const odd&) const { return fill(m), true; }
};
using many = std::variant<int, char, short, long, bool, float, double, unsigned, signed char, unsigned char, long long, unsigned long, odd>;
int main() {
    many v, w;
    v.emplace<12>(), w.emplace<12>();
    long sum = 0;
    const auto keeps = [&](auto change) {
        m.clear();
        m[1] = 5;
        long& a = m[1];
        change();
        sum += a;
    };
    keeps([&] { std::visit([](auto&&) { fill(m); }, v); });
    keeps([&] { many x = v; });
    keeps([&] { v = w; });
    keeps([&] { sum += v == w; });
    printf("%ld\n", sum);
}

//# overrides_a_streambuf: stable, stable, check
std::map<int, long> m, n;
struct counts : std::streambuf {
    int overflow(int c) override { return fill(m), c; }
    ~counts() { fill(n); }
};
struct keeps : std::streambuf {
    const char* last = nullptr;
    std::streamsize xsputn(const char* s, std::streamsize size) override { return last = s, size; }
};
int main() {
    m[1] = 5, n[1] = 6;
    long &a = m[1], &b = n[1];
    std::unique_ptr<std::streambuf> p(new counts);
    std::ostream(p.get()) << 12;
    p.reset();
    keeps k;
    std::ostream out(&k);
    std::map<int, std::string> names;
    names[1] = "abc";
    out << names[1];
    for (int i = 9; i < 999; ++i) names[i] = "x";
    printf("%ld %ld %s\n", a, b, k.last);
}

//# overrides_a_facet: stable, stable, stable
std::map<int, long> m, n, o;
struct grouping : std::numpunct<char> { std::string do_grouping() const override { return fill(m), "\3"; } };
struct category : std::error_category {
    const char* name() const noexcept override { return "mine"; }
    std::string message(int) const override { return fill(n), "text"; }
};
struct error : std::exception { const char* what() const noexcept override { return fill(o), "error"; } };
int main() {
    std::ostringstream s;
    s.imbue(std::locale(std::locale::classic(), new grouping));
    m[1] = n[1] = o[1] = 5;
    long &a = m[1], &b = n[1], &c = o[1];
    s << 12345;
    const category mine;
    const std::string text = std::error_code(1, mine).message();
    const error e;
    const std::exception& x = e;
    const std::string what = x.what();
    printf("%s %s %s %ld %ld %ld\n", s.str().c_str(), text.c_str(), what.c_str(), a, b, c);
}

//# override_keeps_itself: stable
struct error : std::exception {
    long n = 7;
    const char* what() const noexcept override;
};
const error* last;
const char* error::what() const noexcept { return last = this, "error"; }
int main() {
    std::map<int, error> m;
    const std::exception& e = m[1];
    e.what();
    for (int i = 9; i < 999; ++i) m[i].n = i;
    printf("%ld\n", last->n);
}

//# stream_calls_back: stable
std::map<int, long> m;
void changed(std::ios_base::event, std::ios_base&, int) { fill(m); }
int main() {
    std::ostringstream s;
    s.register_callback(changed, 0);
    m.clear();
    m[1] = 5;
    long& a = m[1];
    s.imbue(std::locale::classic());
    printf("%ld\n", a);
}

//# overrides_a_memory_resource: stable, stable
std::map<int, long> m, n;
struct counts : std::pmr::memory_resource {
    void* do_allocate(std::size_t size, std::size_t) override { return std::malloc(size); }
    void do_deallocate(void* p, std::size_t, std::size_t) override { fill(m), std::free(p); }
    bool do_is_equal(const std::pmr::memory_resource& o) const noexcept override { return this == &o; }
};
struct error : std::exception { ~error() { fill(n); } };
int main() {
    counts c;
    std::pmr::unsynchronized_pool_resource pool(&c);
    static_cast<void>(pool.allocate(100));
    std::shared_ptr<std::exception> e(static_cast<std::exception*>(new error));
    m[1] = 5;
    long& a = m[1];
    pool.release();
    n[1] = 6;
    long& b = n[1];
    e.reset();
    printf("%ld %ld\n", a, b);
}

//# exception_ptr_ends_one: stable, stable
std::map<int, long> m, n;
struct error : std::exception { ~error() { fill(m); } };
struct other { ~other() { fill(n); } };
int main() {
    std::exception_ptr p = std::make_exception_ptr(error()), q;
    try {
        throw other();
    } catch (...) {
        q = std::current_exception();
    }
    m.clear(), n.clear();
    m[1] = 5, n[1] = 6;
    long &a = m[1], &b = n[1];
    p = nullptr, q = nullptr;
    printf("%ld %ld\n", a, b);
}

//# streams_change_nothing: fast, fast
struct counts : std::streambuf { int n = 0; int overflow(int c) override { return ++n, c; } };
int main() {
    std::map<int, long> m;
    m[1] = 5;
    long& a = m[1];
    counts c;
    std::ostream out(&c);
    out << a << "x" << std::string("y") << 1.5 << std::endl;
    std::ostringstream s;
    s << a << out.rdbuf() << m.size();
    a = 6;
    printf("%ld %zu\n", a, m.size());
    fill(m);
    std::map<int, int> visited;
    std::variant<int, long> v = 3, w = 2L;
    int& b = visited[1];
    std::visit([&](auto x, auto y) { b += int(x + y); }, v, w);
    printf("%d\n", b);
}

//# end_at_break: check
struct grow {
    std::map<int, long>& m;
    ~grow() { fill(m, 300); }
};
int main() {
    std::map<int, long> m;
    long* p;
    for (;;) {
        grow g{m};
        p = &m[2];
        break;
    }
    *p = 4;
    printf("%ld\n", m[2]);
}

//# end_at_goto: check
struct grow {
    std::map<int, long>& m;
    ~grow() { fill(m, 300); }
};
long* f(std::map<int, long>& m) {
    long* p;
    {
        grow g{m};
        p = &m[2];
        goto end;
    }
end:
    return p;
}
int main() {
    std::map<int, long> m;
    *f(m) = 4;
    printf("%ld\n", m[2]);
}

//# end_on_one_of_the_ways: check
struct grow {
    std::map<int, long>& m;
    ~grow() { fill(m, 300); }
};
long f(std::map<int, long>& m, int c) {
    long* p = &m[2];
    for (int i = 0; i < 3; ++i) {
        grow g{m};
        if (i == c) break;
        if (i == 7) return 1;
    }
    *p = 4;
    return m[2];
}
int main() {
    std::map<int, long> m;
    printf("%ld\n", f(m, 1));
}

//# end_at_continue: check
struct grow {
    std::map<int, long>& m;
    ~grow() { fill(m, 300); }
};
long f(std::map<int, long>& m) {
    long* p = &m[2];
    for (int i = 0; i < 3; ++i) {
        grow g{m};
        if (i == 1) continue;
        if (i == 2) return *p;
    }
    return 1;
}
int main() {
    std::map<int, long> m;
    printf("%ld\n", f(m));
}

//# end_at_throw_from_lambda: stable
struct grow {
    std::map<int, long>& m;
    ~grow() { fill(m, 300); }
};
int main() {
    std::map<int, long> m;
    long* p = nullptr;
    auto f = [&] {
        grow g{m};
        p = &m[2];
        throw 1;
    };
    try {
        f();
    } catch (int) {
        *p = 4;
    }
    printf("%ld\n", m[2]);
}

//# end_at_throw_from_member: check
struct grow {
    std::map<int, long>& m;
    ~grow() { fill(m, 300); }
};
struct owner {
    std::map<int, long> m;
    long* p = nullptr;
    void f() {
        grow g{m};
        p = &m[2];
        throw 1;
    }
};
int main() {
    owner o;
    try {
        o.f();
    } catch (int) {
        *o.p = 4;
    }
    printf("%ld\n", o.m[2]);
}

//# end_after_last_use: fast
struct grow {
    std::map<int, long>& m;
    ~grow() { fill(m, 300); }
};
long f(std::map<int, long>& m, int c) {
    for (int i = 0; i < 3; ++i) {
        grow g{m};
        long& p = m[2];
        p = i;
        if (i == c) break;
        if (i == 7) return p;
    }
    return m[2];
}
int main() {
    std::map<int, long> m;
    printf("%ld\n", f(m, 1));
}

//# order_through_pointer_delete_loop: check
struct node { int cost; };
struct cheaper { bool operator()(const node* a, const node* b) const { return a->cost < b->cost; } };
int main() {
    std::set<node*, cheaper> s;
    for (int i = 0; i < 900; ++i) s.insert(new node{i});
    long sum = 0;
    for (auto* p : s) sum += p->cost, delete p;
    printf("%ld\n", sum);
}

//# order_by_conversion_to_function: check
int table[9] = {5, 4, 3, 2, 1};
bool by_table(int a, int b) { return table[a] < table[b]; }
struct converts {
    using function = bool (*)(int, int);
    operator function() const { return by_table; }
};
int main() {
    std::set<int, converts> s;
    s.insert(1), s.insert(2);
    printf("%d\n", *s.begin());
}

//# order_through_union: check
struct by_pointee {
    bool operator()(std::intptr_t a, std::intptr_t b) const {
        union { std::intptr_t n; int* p; } x, y;
        x.n = a, y.n = b;
        return *x.p < *y.p;
    }
};
int main() {
    int a = 2, b = 1;
    std::set<std::intptr_t, by_pointee> s;
    s.insert(reinterpret_cast<std::intptr_t>(&a)), s.insert(reinterpret_cast<std::intptr_t>(&b));
    printf("%zu\n", s.size());
}

//# order_through_reinterpreted_key: check
struct by_pointee {
    bool operator()(const std::intptr_t& a, const std::intptr_t& b) const { return **reinterpret_cast<int* const*>(&a) < *reinterpret_cast<int* const&>(b); }
};
int main() {
    int a = 2, b = 1;
    std::set<std::intptr_t, by_pointee> s;
    s.insert(reinterpret_cast<std::intptr_t>(&a)), s.insert(reinterpret_cast<std::intptr_t>(&b));
    printf("%zu\n", s.size());
}

//# insert_lists: fast, fast, fast, fast
int main() {
    std::set<std::string> s;
    std::map<std::string, std::string> m;
    std::unordered_set<std::string> u;
    std::unordered_map<std::string, std::string> v;
    s.insert({"a", "b"}), s.insert({"c"}), s = {"d", "e"}, s.insert({"f", "g"});
    m.insert({{"a", "b"}, {"c", "d"}}), m.insert({"e", "f"});
    u.insert({"a", "b"}), v.insert({{"a", "b"}, {"c", "d"}});
    printf("%zu %zu %zu %zu\n", s.size(), m.size(), u.size(), v.size());
}

//# comparison_converts_key: check, check, fast, fast, fast
struct target { int r; };
struct holder { target* p; operator int() const { return p->r; } };
struct by_int { bool operator()(int a, int b) const { return a < b; } };
struct base { int a; };
struct derived : base { int b; };
struct by_base { bool operator()(const base& x, const base& y) const { return x.a < y.a; } };
int main() {
    std::set<holder, std::less<int>> s;
    std::set<holder, by_int> t;
    std::set<short, std::less<int>> u;
    std::set<int, std::less<>> v;
    std::set<derived, by_base> w;
    for (int i = 0; i < 900; ++i) s.insert({new target{i * 2}}), t.insert({new target{i * 2}}), u.insert(short(i)), v.insert(i), w.insert({{i % 100}, i});
    printf("%zu %zu %zu %zu %zu\n", s.size(), t.size(), u.size(), v.size(), w.size());
    for (auto& o : s) delete o.p;
    for (auto& o : t) delete o.p;
}

//# comparison_makes_other_type: check, check, fast
int salt = 1;
struct made { int v; made(int i) : v(i * salt) {} };
struct by_made { bool operator()(const made& a, const made& b) const { return a.v < b.v; } };
struct noisy { int v; noisy(int i) : v(i) {} noisy(const noisy& o) : v(o.v * salt) {} };
struct by_copy { bool operator()(noisy a, noisy b) const { return a.v < b.v; } };
struct by_text { bool operator()(std::string a, std::string b) const { return a > b; } };
int main() {
    std::set<int, by_made> s;
    std::set<noisy, by_copy> t;
    std::set<std::string, by_text> u;
    for (int i = 0; i < 300; ++i) s.insert(i), t.insert(noisy(i)), u.insert(std::to_string(i));
    printf("%zu %zu %zu\n", s.size(), t.size(), u.size());
}

//# comparison_reads_through_a_cast: check, check, check, fast
struct base { int r; virtual ~base() = default; };
struct derived : virtual base { derived(int i) { r = i; } };
struct plain : base { plain(int i) { r = i; } };
struct by_base { bool operator()(const base* a, const base* b) const { return a < b; } };
struct by_whole { bool operator()(base* a, base* b) const { return dynamic_cast<void*>(a) < dynamic_cast<void*>(b); } };
int main() {
    std::set<derived*, std::less<base*>> s;
    std::set<derived*, by_base> t;
    std::set<base*, by_whole> u;
    std::set<plain*, by_base> v; // Here the base is at a fixed place.
    for (int i = 0; i < 900; ++i) s.insert(new derived(i)), t.insert(new derived(i)), u.insert(new plain(i)), v.insert(new plain(i));
    printf("%zu %zu %zu %zu\n", s.size(), t.size(), u.size(), v.size());
    for (auto* p : s) delete p;
    for (auto* p : t) delete p;
    for (auto* p : u) delete p;
    for (auto* p : v) delete p;
}

//# comparison_with_overloads: check, fast
struct target { int r; };
struct holder { target* p; int id; operator int() const { return p->r; } };
struct odd { bool operator()(holder&, holder&) const { return false; } bool operator()(int a, int b) const { return a < b; } };
struct both {
    using is_transparent = void;
    bool operator()(const holder& a, const holder& b) const { return a.id < b.id; }
    bool operator()(const holder& a, int b) const { return a.id < b; }
    bool operator()(int a, const holder& b) const { return a < b.id; }
};
int main() {
    std::set<holder, odd> s;
    std::set<holder, both> t;
    for (int i = 0; i < 900; ++i) s.insert({new target{i * 2}, i}), t.insert({new target{i * 2}, i});
    printf("%zu %zu %d\n", s.size(), t.size(), t.find(5)->id);
    for (auto& o : s) delete o.p;
    for (auto& o : t) delete o.p;
}

//# table_key_over_change: stable
int main() {
    std::unordered_set<int> s{1, 2, 3};
    const int& k = *s.find(2); // The iterator would find its key again, but k does not move along.
    for (int i = 10; i < 2000; ++i) s.insert(i);
    printf("%d\n", k);
}

//# table_text_over_change: stable
int main() {
    std::unordered_map<std::string, int> m{{"one", 1}};
    const std::string& k = m.find("one")->first;
    for (int i = 10; i < 2000; ++i) m[std::to_string(i)] = i;
    printf("%s\n", k.c_str());
}

//# table_value_over_change: stable
int main() {
    std::unordered_map<int, long> m{{1, 1}};
    long& v = m.find(1)->second;
    fill(m);
    v = 7;
    printf("%ld\n", m[1]);
}

//# table_half_over_change: stable
int main() {
    std::unordered_map<int, long> m{{1, 1}};
    auto&& [k, v] = *m.begin();
    fill(m);
    v = 7;
    printf("%d %ld\n", k, m[1]);
}

//# table_insert_in_loop: stable
int main() {
    std::unordered_map<int, long> m{{1, 1}};
    m.reserve(5000);
    for (auto& [k, v] : m) {
        if (k != 1) break;
        fill(m);
        v = 7;
    }
    printf("%ld\n", m[1]);
}

//# table_key_returned: stable
const std::string& name(const std::unordered_set<std::string>& s) { return *s.find("a name that is rather long"); }
int main() {
    std::unordered_set<std::string> s{"a name that is rather long"};
    const std::string& k = name(s);
    for (int i = 10; i < 2000; ++i) s.insert(std::to_string(i));
    printf("%s\n", k.c_str());
}

//# table_key_outlives_iterator: fast, fast
const std::string& name(const std::unordered_set<std::string>& s) { return *s.find("a name that is rather long"); }
const std::string& name(const std::unordered_map<std::string, int>& m) { return m.find("a name that is rather long")->first; }
int main() {
    std::unordered_set<std::string> s{"a name that is rather long"};
    std::unordered_map<std::string, int> m{{"a name that is rather long", 1}};
    printf("%s %s\n", name(s).c_str(), name(m).c_str());
}

//# table_iterator_reads_again: fast
int main() {
    std::unordered_map<int, long> m{{1, 1}};
    const auto it = m.find(1);
    fill(m);
    it->second += 6;
    printf("%d %ld\n", it->first, m[1]);
}

//# table_writes_through: fast
int main() {
    std::unordered_map<int, long> m{{1, 2}, {3, 4}};
    for (auto& p : m) p.second *= 7;
    for (auto& [k, v] : m) v += k;
    for (auto&& p : m) ++p.second;
    for (auto it = m.begin(); it != m.end(); ++it) (*it).second *= 2, it->second += 1;
    std::for_each(m.begin(), m.end(), [](auto&& p) { p.second += 100; });
    printf("%ld %ld\n", m[1], m[3]);
}

//# table_copies: fast
int main() {
    std::unordered_map<int, long> m{{1, 2}, {3, 4}};
    long n = 0;
    for (auto p : m) p.second *= 2, n += p.second;
    auto p = *m.find(1);
    p.second = 50;
    printf("%ld %ld\n", n, p.second);
    const std::pair<const int, long> q = *m.find(3);
    fill(m);
    printf("%ld %ld\n", q.second, m[1]);
}

//# table_erase_by_own_key: fast, fast
int main() {
    std::unordered_set<std::string> s;
    std::unordered_map<std::string, int> m;
    for (int i = 0; i < 300; ++i) s.insert(std::to_string(i)), m[std::to_string(i)] = i;
    while (s.size() > 7) s.erase(*s.begin());
    while (m.size() > 7) m.erase(m.begin()->first);
    printf("%zu %zu\n", s.size(), m.size());
}

//# picked_table_key: fast --pick
int main() {
    std::set<int> s{1, 2, 3};
    const int& k = *s.find(2); // A copy with fastset, but not with a hash table.
    for (int i = 10; i < 2000; ++i) s.insert(i);
    printf("%d\n", k);
}

//# picked_table_argument: fast --pick
int grow(std::set<int>& s) {
    for (int i = 10; i < 2000; ++i) s.insert(i);
    return 1;
}
int sum(const int& a, int b) { return a + b; }
int main() {
    std::set<int> s{1, 2, 3};
    printf("%d\n", sum(*s.find(2), grow(s)));
}

//# lambda_keeps_argument: check
int main() {
    std::map<int, int> m{{1, 1}};
    int* p = nullptr;
    std::for_each(m.begin(), m.end(), [&](auto&& e) { p = &e.second; });
    fill(m);
    printf("%d\n", *p);
}

//# lambda_keeps_argument_of_call: check
template<class T, class F>
void with(T& x, F f) { f(x); }
int main() {
    std::map<int, int> m;
    std::vector<int*> v;
    with(m[1], [&](int& x) { v.push_back(&x); });
    fill(m);
    printf("%d\n", *v[0]);
}

//# lambda_keeps_table_key: check
int main() {
    std::unordered_set<std::string> s{"a"};
    const std::string* p = nullptr;
    std::ranges::for_each(s, [&](const std::string& x) { p = &x; });
    for (int i = 0; i < 2000; ++i) s.insert(std::to_string(i));
    printf("%s\n", p->c_str());
}

//# lambda_keeps_half: check
int main() {
    std::unordered_map<int, long> m{{1, 2}};
    long* p = nullptr;
    std::apply([&](auto&, auto& x) { p = &x; }, *m.begin());
    fill(m);
    printf("%ld\n", *p);
}

//# lambda_keeps_other_pointer: fast
int main() {
    std::unordered_map<int, int*> m{{1, new int(4)}};
    std::unique_ptr<int> p;
    int* q = nullptr;
    const auto take = [&](int* x) { q = x; };
    for (const auto& [k, x] : m) take(x);
    m[2] = nullptr;
    p.reset(q);
    printf("%d\n", *q);
}

//# views_of_table_keys: stable
int main() {
    std::unordered_set<std::string> s{"a"};
    std::vector<std::string_view> v(s.begin(), s.end());
    for (int i = 0; i < 2000; ++i) s.insert(std::to_string(i));
    printf("%c\n", v[0][0]);
}

//# views_of_table_keys_assigned: stable
int main() {
    std::unordered_set<std::string> s{"a"};
    std::vector<std::string_view> v;
    v.assign(s.begin(), s.end());
    for (int i = 0; i < 2000; ++i) s.insert(std::to_string(i));
    printf("%c\n", v[0][0]);
}

//# views_of_table_keys_copied: stable
int main() {
    std::unordered_set<std::string> s{"a"};
    std::vector<std::string_view> v;
    std::copy(s.begin(), s.end(), std::back_inserter(v));
    for (int i = 0; i < 2000; ++i) s.insert(std::to_string(i));
    printf("%c\n", v[0][0]);
}

//# views_of_table_keys_by_range: stable
int main() {
    std::unordered_set<std::string> s{"a"};
    std::vector<std::string_view> v;
    std::ranges::copy(s, std::back_inserter(v));
    for (int i = 0; i < 2000; ++i) s.insert(std::to_string(i));
    printf("%c\n", v[0][0]);
}

//# views_in_member: check
struct names {
    std::set<std::string> s{"a"};
    std::vector<std::string_view> v;
    void look() { v.assign(s.begin(), s.end()); }
    void add() { for (int i = 0; i < 2000; ++i) s.insert(std::to_string(i)); }
};
int main() {
    names n;
    n.look();
    n.add();
    printf("%c\n", n.v[0][0]);
}

//# references_to_table_keys: stable
int main() {
    std::unordered_set<int> s{1};
    std::vector<std::reference_wrapper<const int>> v(s.begin(), s.end());
    for (int i = 0; i < 2000; ++i) s.insert(i);
    printf("%d\n", v[0].get());
}

//# pointers_copied_from_set: stable, fast
int main() {
    std::map<int, int> m{{1, 1}};
    std::set<int*> s{&m[1]};
    std::vector<int*> v;
    v.insert(v.end(), s.begin(), s.end());
    fill(m);
    printf("%d\n", *v[0]);
}

//# pointers_copied_from_table: fast
int main() {
    int x = 1, y = 2;
    std::unordered_set<int*> s{&x};
    std::vector<int*> v(s.begin(), s.end());
    std::copy(s.begin(), s.end(), std::back_inserter(v));
    s.insert(&y);
    printf("%d\n", *v[0] + *v[1]);
}

//# lambda_in_lambda_keeps_argument: check
int main() {
    std::set<std::string> s{"a"};
    const std::string* p = nullptr;
    const auto look = [&](const std::string& x) { [&] { p = &x; }(); };
    look(*s.begin());
    for (int i = 0; i < 2000; ++i) s.insert(std::to_string(i));
    printf("%s\n", p->c_str());
}

//# lambda_in_lambda_returns_argument: stable
int main() {
    std::map<int, long> m;
    const auto look = [&](long& x) { return [&] { return [&] { return &x; }(); }(); };
    long* p = look(m[1]);
    fill(m);
    printf("%ld\n", *p);
}

//# lambda_in_lambda_reads_argument: fast
int main() {
    std::map<int, long> m{{1, 2}};
    std::vector<int> v{3, 1, 2};
    const auto order = [&](const long& x) { std::sort(v.begin(), v.end(), [&](int a, int b) { return a * x < b * x; }); };
    order(m[1]);
    fill(m);
    printf("%d\n", v[0]);
}

//# lambda_keeps_in_own_capture: check, check
int main() {
    std::map<int, long> m, n;
    auto last = [p = static_cast<long*>(nullptr)](long* x) mutable {
        if (x) p = x;
        return p;
    };
    auto all = [v = std::vector<long*>()](long& x) mutable {
        v.push_back(&x);
        return v[0];
    };
    long other = 0;
    last(&m[1]), all(n[1]);
    fill(m), fill(n);
    printf("%ld %ld\n", *last(nullptr), *all(other));
}

//# views_of_keys_assigned: check, check, check, check
int main() {
    std::map<std::string, int> a{{"a", 1}}, b = a, c = a, d = a;
    std::optional<std::string_view> v;
    std::pair<std::string_view, int> w;
    std::tuple<std::string_view, int> x;
    std::string_view y;
    int n = 0;
    v = a.begin()->first;
    w = *b.begin();
    x = *c.begin();
    std::tie(y, n) = *d.begin();
    for (auto* m : {&a, &b, &c, &d}) for (int i = 0; i < 2000; ++i) (*m)[std::to_string(i)] = i;
    printf("%c %c %c %c\n", (*v)[0], w.first[0], std::get<0>(x)[0], y[0]);
}

//# views_of_keys_filled_in: stable, stable, stable
void more(std::set<std::string>& s) { for (int i = 0; i < 2000; ++i) s.insert(std::to_string(i)); }
int main() {
    std::set<std::string> a{"a"}, b{"b"}, c{"c"};
    std::vector<std::string_view> v(2);
    std::fill(v.begin(), v.end(), *a.begin());
    std::string_view w;
    std::exchange(w, *b.begin());
    const auto x = std::make_unique<std::string_view>(*c.begin());
    more(a), more(b), more(c);
    printf("%c %c %c\n", v[1][0], w[0], (*x)[0]);
}

//# views_of_keys_by_view: stable
int main() {
    std::unordered_map<std::string, int> m{{"a", 1}};
    std::vector<std::string_view> v;
    std::ranges::copy(m | std::views::keys, std::back_inserter(v));
    for (int i = 0; i < 2000; ++i) m[std::to_string(i)] = i;
    printf("%c\n", v[0][0]);
}

//# copies_of_keys: fast, fast
int main() {
    std::set<std::string> s{"a"};
    std::map<std::string, int> m{{"b", 1}};
    std::optional<std::string> a;
    std::pair<std::string, int> b;
    std::vector<std::string> c(2), d(s.begin(), s.end()), e;
    a = *s.begin();
    b = *m.begin();
    std::fill(c.begin(), c.end(), *s.begin());
    std::ranges::copy(m | std::views::keys, std::back_inserter(e));
    const auto f = std::make_unique<std::string>(*s.begin());
    for (int i = 0; i < 2000; ++i) s.insert(std::to_string(i)), m[std::to_string(i)] = i;
    printf("%s %s %s %s %s %s\n", a->c_str(), b.first.c_str(), c[1].c_str(), d[0].c_str(), e[0].c_str(), f->c_str());
}

//# emplaced_with_reference: stable, stable, stable
struct keeps_reference {
    keeps_reference(int& a, int b) : at(&a), more(b) {}
    int* at;
    int more;
};
int main() {
    std::map<int, int> a{{1, 1}}, b{{1, 2}}, c{{1, 3}};
    std::vector<keeps_reference> v;
    v.emplace_back(a[1], 1);
    std::optional<keeps_reference> o;
    o.emplace(b[1], 1);
    std::variant<int, keeps_reference> w(std::in_place_index<1>, c[1], 1);
    for (int i = 9; i < 2000; ++i) a[i], b[i], c[i];
    printf("%d %d %d\n", *v[0].at, *o->at, *std::get<1>(w).at);
}

//# emplaced_with_view: stable, stable, stable
struct keeps_view {
    keeps_view(std::string_view a, int b) : name(a), more(b) {}
    std::string_view name;
    int more;
};
int main() {
    std::set<std::string> a{"a"}, b{"b"}, c{"c"};
    std::vector<keeps_view> v;
    for (const auto& x : a) v.emplace_back(x, 1);
    const auto u = std::make_unique<keeps_view>(*b.begin(), 1);
    const auto s = std::make_shared<keeps_view>(*c.begin(), 1);
    for (int i = 0; i < 2000; ++i) a.insert(std::to_string(i)), b.insert(std::to_string(i)), c.insert(std::to_string(i));
    printf("%c%c%c\n", v[0].name[0], u->name[0], s->name[0]);
}

//# emplaced_without_constructor: stable, stable
struct plain_view {
    std::string_view name;
    int more;
};
struct plain_reference {
    int& at;
    int more;
};
int main() {
    std::set<std::string> a{"a"};
    std::map<int, int> b{{1, 1}};
    std::vector<plain_view> v;
    std::vector<plain_reference> w;
    v.emplace_back(*a.begin(), 1);
    w.emplace_back(b[1], 1);
    for (int i = 9; i < 2000; ++i) a.insert(std::to_string(i)), b[i];
    printf("%c %d\n", v[0].name[0], w[0].at);
}

//# emplaced_in_a_map: stable, fast
struct keeps_address {
    keeps_address(int& a) : at(&a) {}
    int* at;
};
int main() {
    std::map<int, int> s{{1, 1}};
    std::map<int, keeps_address> m;
    m.try_emplace(1, s[1]);
    for (int i = 9; i < 2000; ++i) s[i];
    printf("%d\n", *m.begin()->second.at);
}

//# made_as_its_base: stable
struct shape {
    virtual ~shape() = default;
    virtual int size() const = 0;
};
struct square : shape {
    square(const int& a) : side(a) {}
    int size() const override { return side * side; }
    const int& side;
};
int main() {
    std::map<int, int> s{{1, 3}};
    std::vector<std::unique_ptr<shape>> v;
    v.push_back(std::make_unique<square>(s[1]));
    for (int i = 9; i < 2000; ++i) s[i];
    printf("%d\n", v[0]->size());
}

//# emplaced_copies: fast, fast, fast
struct keeps_copy {
    keeps_copy(const std::string& a, int b) : name(a), more(b) {}
    std::string name;
    int more;
};
struct plain_copy {
    std::string name;
    int more;
};
int main() {
    std::set<std::string> a{"a"}, b{"b"};
    std::map<int, int> c{{1, 1}};
    std::vector<keeps_copy> v;
    std::vector<plain_copy> w;
    for (const auto& x : a) v.emplace_back(x, c[1]);
    for (const auto& x : b) w.emplace_back(x, c[1]);
    const auto u = std::make_unique<keeps_copy>(*a.begin(), c[1]);
    for (int i = 9; i < 2000; ++i) a.insert(std::to_string(i)), b.insert(std::to_string(i)), c[i];
    printf("%c%c%c %d\n", v[0].name[0], w[0].name[0], u->name[0], v[0].more);
}

//# back_from_the_end: fast, fast, fast, fast, fast
int main() {
    std::set<int> a{1, 2, 3};
    std::map<int, int> b{{1, 2}, {3, 4}};
    std::set<int> c{1, 2, 3}, d{1, 2, 3}, e{1, 2, 3};
    auto i = c.end();
    std::advance(i, -2);
    int back = -1;
    printf("%d %d %d %d %d\n", *std::prev(a.end()), std::prev(b.end(), 2)->second, *i, *std::next(d.end(), back), *std::prev(e.rend()));
}

//# back_in_a_template: fast, fast, fast
template <class C>
auto& last(C& c) { return *std::prev(c.end()); }
struct ids {
    const auto& all() const { return in; }
    std::set<int> in{1, 2, 3};
};
int main() {
    std::map<int, int> a{{1, 2}, {3, 4}};
    std::set<std::pair<int, int>> b{{1, 2}, {3, 4}};
    auto greatest = [](auto i) { return *std::prev(i); };
    printf("%d %d %d\n", last(a).second, greatest(b.end()).second, *std::prev(ids().all().end()));
}

//# back_through_a_view: fast, fast
int main() {
    std::map<int, int> a{{1, 2}, {3, 4}};
    std::set<int> b{1, 2, 3};
    auto v = a | std::views::transform([](const auto& x) -> const int& { return x.second; });
    auto w = b | std::views::filter([](int x) { return x < 3; });
    printf("%d %d\n", *std::prev(v.end()), *std::prev(w.end()));
}

//# kind_of_iterator: fast, fast
template <class I>
int kind(I) {
    if constexpr (std::is_base_of_v<std::bidirectional_iterator_tag, typename std::iterator_traits<I>::iterator_category>) return 2;
    else return 1;
}
int main() {
    std::set<int> a{1, 2, 3}, b{1, 2, 1, 2};
    const int two[] = {1, 2};
    printf("%d %d\n", kind(a.begin()), *std::find_end(b.begin(), b.end(), two, two + 2));
}

//# only_forward: fast, fast
int main() {
    std::set<int> a{1, 2, 3};
    std::map<int, int> b{{1, 2}, {3, 4}};
    auto i = b.begin();
    std::advance(i, 1);
    printf("%d %d %d %d\n", *std::next(a.begin()), *std::next(a.begin(), a.size() / 2), i->second, *--a.end());
    for (auto r = std::make_reverse_iterator(a.end()); r != std::make_reverse_iterator(a.begin()); ++r) printf("%d\n", *r);
}

//# emplaced_with_wrapper: stable, stable, stable, stable
struct plain_wrapper {
    std::reference_wrapper<int> at;
    int more;
};
struct perhaps_wrapper {
    std::optional<std::reference_wrapper<int>> at;
    int more;
};
int main() {
    std::map<int, int> a{{1, 1}}, b{{1, 2}}, c{{1, 3}}, d{{1, 4}};
    std::vector<plain_wrapper> v;
    v.emplace_back(a[1], 1);
    const auto u = std::make_unique<plain_wrapper>(b[1], 1);
    std::vector<perhaps_wrapper> w;
    w.emplace_back(c[1], 1);
    const auto x = std::make_unique<std::reference_wrapper<int>>(d[1]);
    for (int i = 9; i < 2000; ++i) a[i], b[i], c[i], d[i];
    printf("%d %d %d %d\n", v[0].at.get(), u->at.get(), w[0].at->get(), x->get());
}
