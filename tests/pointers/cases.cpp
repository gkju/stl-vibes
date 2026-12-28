// Small programs for check.py and switch.py, which run each one by itself: the
// lines up to the first "//#" and those of the program. After its name come the
// answers that the tool must give, in the order that the containers are declared.
// "check" and "stable" both keep a container away from the fast types.
//
// Most of these keep a pointer in a way that is hard to follow.

#include <algorithm>
#include <any>
#include <array>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <future>
#include <iterator>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <numeric>
#include <optional>
#include <ranges>
#include <set>
#include <span>
#include <sstream>
#include <string>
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

//# container_refwrap: check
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

//# comparator_changes: stable, fast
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

//# std_bind: check
void grow(std::map<int, long>& m) { fill(m); }
int main() {
    std::map<int, long> m;
    auto f = std::bind(grow, std::ref(m));
    long& a = m[1];
    a = 7;
    f();
    printf("%ld\n", a);
}

//# std_bind_copy: check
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

//# uset_ref_kept: check, fast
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
