// Times the algorithms that take lambdas, floats and mixed key types against std
// and against plain loops, which the compiler vectorises where it can. Build with
// strict floating point. Usage: wider [--ops a,b] [--types f32,i32] [--sizes 1,16]
// [--ms per-sample] [--rounds n] [--seed n] > out.csv
// Define BENCH_EASTL, add EASTL and EABase to the include path, and compile
// EASTL's source/allocator_eastl.cpp along, to time EASTL too.
#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>

#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <random>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#ifdef BENCH_EASTL
#include <EASTL/algorithm.h>
#include <EASTL/numeric.h>
#include <EASTL/sort.h>
// EASTL leaves its allocation functions to the program.
void* operator new[](std::size_t n, const char*, int, unsigned, const char*, int) { return ::operator new[](n); }
void* operator new[](std::size_t n, std::size_t align, std::size_t, const char*, int, unsigned, const char*, int) {
    return ::operator new[](n, std::align_val_t(align));
}
#endif

namespace {

using clock_type = std::chrono::steady_clock;

// The compiler must assume that this reads the value and changes any memory.
template<class T>
void keep(const T& x) { asm volatile("" : : "g"(&x) : "memory"); }

struct options {
    std::string ops, types, sizes;
    double ms = 0.4;
    int rounds = 7;
    unsigned seed = 11;
} opt;

bool listed(const std::string& list, const std::string& name) {
    return list.empty() || ("," + list + ",").find("," + name + ",") != std::string::npos;
}

// A pool of inputs. Each call reads the next one, so that a branch predictor
// cannot learn a short input by heart. They lie apart like separate allocations,
// at multiples of 16 bytes and with no two in one vector.
// Enough elements that a branch predictor cannot learn them.
template<class T>
struct pool {
    std::size_t n, stride, count;
    std::vector<T> a, b, out, work;
    explicit pool(std::size_t size)
        : n(size), stride(((n * sizeof(T) + 15) / 16 * 16 + 80) / sizeof(T)),
          count(std::max<std::size_t>(1, (1 << 17) / stride)),
          a(stride * count), b(stride * count), out(2 * n + 64), work(stride * count) {}
};

template<class T>
using operation = std::function<void(pool<T>&, std::size_t calls)>;

// Scalar loops whose control flow does not depend on the data, for the algorithms
// where a plain loop has a branch that random data makes unpredictable. They may
// write one element past their output.
namespace branch_free {

// Without this both compilers turn some of the arithmetic below back into branches.
inline std::ptrdiff_t bit(bool x) {
    std::ptrdiff_t b = x;
    asm("" : "+r"(b));
    return b;
}

template<class T, class P>
T* copy_if(const T* a, const T* e, T* to, P pred) {
    for (; a != e; ++a) {
        const T x = *a;
        *to = x;
        to += bit(pred(x));
    }
    return to;
}

template<class T, class P>
T* partition(T* a, T* e, P pred) {
    T* to = a;
    for (; a != e; ++a) {
        const T x = *a;
        *a = *to;
        *to = x;
        to += bit(pred(x));
    }
    return to;
}

template<class T, class P>
T* stable_partition(T* a, T* e, T* scratch, P pred) {
    T* to = a;
    T* no = scratch;
    for (; a != e; ++a) {
        const T x = *a;
        const auto keep = bit(pred(x));
        *to = x;
        *no = x;
        to += keep;
        no += 1 - keep;
    }
    std::copy(scratch, no, to);
    return to;
}

template<class T>
const T* lower_bound(const T* lo, std::ptrdiff_t len, T key) {
    while (len > 1) {
        const auto half = len / 2;
        // The fastest form without a branch that each compiler offers.
#ifdef __clang__
        lo = __builtin_unpredictable(lo[half - 1] < key) ? lo + half : lo;
#else
        lo += (lo[half - 1] < key) * half;
#endif
        len -= half;
    }
    return lo + bit(*lo < key);
}

// Index 0: merge, 1: set_union, 2: set_intersection, 3: set_difference.
template<int Op, class T>
T* sorted(const T* a, const T* e, const T* b, const T* f, T* to) {
    while (a != e && b != f) {
        const T x = *a;
        const T y = *b;
        const auto less = bit(x < y), greater = bit(y < x);
        const auto from = reinterpret_cast<std::uintptr_t>(a), other = reinterpret_cast<std::uintptr_t>(b);
        *to = Op < 2 ? *reinterpret_cast<const T*>(from ^ ((from ^ other) & -static_cast<std::uintptr_t>(greater))) : x;
        to += Op < 2 ? 1 : Op == 2 ? 1 - less - greater : less;
        a += 1 - greater;
        b += Op == 0 ? greater : 1 - less;
    }
    if (Op != 2) to = std::copy(a, e, to);
    return Op < 2 ? std::copy(b, f, to) : to;
}

} // namespace branch_free

template<class T, class F>
operation<T> each(F f) {
    return [f](pool<T>& p, std::size_t calls) {
        std::size_t at = 0;
        for (std::size_t i = 0; i < calls; ++i) {
            f(p.a.data() + at, p.a.data() + at + p.n, p.b.data() + at, p.out.data());
            at += p.stride;
            if (at == p.a.size()) at = 0;
        }
    };
}

// For algorithms that change their input: work on a copy of the pool, renewed when
// it has been used up. The copying is timed for every implementation, and "copy"
// reports it alone. Copying right before each call would make the first load of
// the call wait for the stores of the copy.
template<class T, class F>
operation<T> changing(F f) {
    return [f](pool<T>& p, std::size_t calls) {
        std::size_t at = 0;
        for (std::size_t i = 0; i < calls; ++i) {
            if (!at) {
                std::memcpy(p.work.data(), p.a.data(), p.a.size() * sizeof(T));
                keep(p.work[0]);
            }
            f(p.work.data() + at, p.work.data() + at + p.n, p.b.data() + at);
            at += p.stride;
            if (at == p.a.size()) at = 0;
        }
    };
}

template<class T>
void report(const char* type, const char* op, std::size_t n, pool<T>& p,
            std::initializer_list<std::pair<const char*, operation<T>>> all) {
    std::vector<std::vector<double>> ns(all.size());
    std::vector<std::size_t> calls(all.size(), 1);
    std::size_t k = 0;
    keep(p.a[0]), keep(p.b[0]), keep(p.out[0]);
    for (const auto& [name, run] : all) {
        // Enough calls for one sample. A single slow run may be an interruption.
        for (int slow = 0; slow < 2;) {
            const auto start = clock_type::now();
            run(p, calls[k]);
            const std::chrono::duration<double, std::milli> took = clock_type::now() - start;
            if (took.count() >= opt.ms / 2) ++slow;
            else calls[k] *= 2, slow = 0;
        }
        ++k;
    }
    for (int round = 0; round < opt.rounds; ++round) { // interleaved, so drift hits all alike
        k = 0;
        for (const auto& [name, run] : all) {
            const auto start = clock_type::now();
            run(p, calls[k]);
            const std::chrono::duration<double, std::nano> took = clock_type::now() - start;
            ns[k].push_back(took.count() / static_cast<double>(calls[k]));
            ++k;
        }
    }
    k = 0;
    for (const auto& [name, run] : all) {
        auto& s = ns[k++];
        std::sort(s.begin(), s.end());
        std::printf("%s,%s,%zu,%s,%.4g,%.4g,%.4g\n", op, type, n, name, s[s.size() / 2], s.front(), s.back());
    }
    std::fflush(stdout);
}

template<class T>
void run(const char* type) {
    if (!listed(opt.types, type)) return;
    std::istringstream sizes(opt.sizes.empty() ? "1,2,4,7,8,15,16,17,24,32,63,64,100,256,1000,4096,32768" : opt.sizes);
    for (std::string size; std::getline(sizes, size, ',');) {
        const std::size_t n = std::stoul(size);
        std::mt19937 rng(opt.seed);
        pool<T> p(n);
        for (auto& x : p.a) x = static_cast<T>(rng() % 100);
        for (auto& x : p.b) x = static_cast<T>(rng() % 100);
        const auto half = [](T x) { return x >= 20 && x < 70; };
        // The same without the branch of &&, for the branch-free loops.
        const auto half_bits = [](T x) { return (x >= 20) & (x < 70); };
        const auto rare = [](T x) { return x == 7; };
        const auto most = [](T x) { return x != 7; };
        // Not vectorisable, to see what an opaque predicate costs.
        static bool table[100];
        for (int i = 0; i < 100; ++i) table[i] = i * 7919 % 13 < 6;
        const auto opaque = [](T x) { return table[static_cast<unsigned>(x)]; };
#define INPUTS [[maybe_unused]] auto a, [[maybe_unused]] auto e, [[maybe_unused]] auto b, [[maybe_unused]] auto... o
#define WITH(library, wrap, ...) wrap<T>([=](INPUTS) { namespace lib = library; __VA_ARGS__ })
#define OP(name, wrap, loop_body, ...) \
        if (listed(opt.ops, name)) \
            report<T>(type, name, n, p, {{"std", WITH(std, wrap, __VA_ARGS__)}, \
                                         {"loop", wrap<T>([=](INPUTS) loop_body)}, \
                                         {"vibes", WITH(vibes, wrap, __VA_ARGS__)}});
#ifdef BENCH_EASTL
#define EASTL_ENTRY(wrap, ...) {"eastl", WITH(eastl, wrap, __VA_ARGS__)},
#else
#define EASTL_ENTRY(wrap, ...)
#endif
// For the names that EASTL has.
#define SHARED_OP(name, wrap, loop_body, ...) \
        if (listed(opt.ops, name)) \
            report<T>(type, name, n, p, {{"std", WITH(std, wrap, __VA_ARGS__)}, \
                                         {"loop", wrap<T>([=](INPUTS) loop_body)}, \
                                         EASTL_ENTRY(wrap, __VA_ARGS__) \
                                         {"vibes", WITH(vibes, wrap, __VA_ARGS__)}});
// The same with a scalar loop that has no unpredictable branch.
#define BRANCHY_OP(name, wrap, loop_body, free_call, ...) \
        if (listed(opt.ops, name)) \
            report<T>(type, name, n, p, {{"std", WITH(std, wrap, __VA_ARGS__)}, \
                                         {"loop", wrap<T>([=](INPUTS) loop_body)}, \
                                         {"branch_free", wrap<T>([=](INPUTS) { keep(branch_free::free_call); })}, \
                                         EASTL_ENTRY(wrap, __VA_ARGS__) \
                                         {"vibes", WITH(vibes, wrap, __VA_ARGS__)}});
#define FILTER(suffix, pred, bits) \
        BRANCHY_OP("copy_if_" suffix, each, { auto to = (o, ...); for (; a != e; ++a) if (pred(*a)) *to++ = *a; keep(to); }, \
           copy_if(a, e, (o, ...), bits), \
           keep(lib::copy_if(a, e, (o, ...), pred));) \
        BRANCHY_OP("remove_if_" suffix, changing, { auto to = a; for (; a != e; ++a) if (!pred(*a)) *to++ = *a; keep(to); }, \
           copy_if(a, e, a, [=](T x) { return !bits(x); }), \
           keep(lib::remove_if(a, e, pred));) \
        SHARED_OP("count_if_" suffix, each, { std::ptrdiff_t c = 0; for (; a != e; ++a) if (pred(*a)) ++c; keep(c); }, \
           keep(lib::count_if(a, e, pred));)
        OP("copy", changing, { keep(a); }, keep(a);)
        FILTER("half", half, half_bits)
        FILTER("rare", rare, rare)
        FILTER("most", most, most)
        FILTER("opaque", opaque, opaque)
        // The same as half, with bounds that only the caller knows.
        T low = 19, high = 70;
        keep(low);
        keep(high);
        const auto between = [low, high](T x) { return low < x && x < high; };
        const auto between_bits = [low, high](T x) { return (low < x) & (x < high); };
        FILTER("between", between, between_bits)
        BRANCHY_OP("partition", changing, { while (a != e) { if (half(*a)) ++a; else std::swap(*a, *--e); } keep(a); },
           partition(a, e, half_bits),
           keep(lib::partition(a, e, half));)
        T* const scratch = p.out.data();
        BRANCHY_OP("stable_partition", changing, { keep(std::stable_partition(a, e, half)); },
           stable_partition(a, e, scratch, half_bits), keep(lib::stable_partition(a, e, half));)
        SHARED_OP("unique", changing, { auto to = a; for (auto i = a; ++i != e;) if (*to != *i) *++to = *i; ++to; keep(to); },
           keep(lib::unique(a, e));)
        SHARED_OP("rotate", changing, { std::reverse(a, a + (e - a) / 3); std::reverse(a + (e - a) / 3, e); std::reverse(a, e); keep(a); },
           keep(lib::rotate(a, a + (e - a) / 3, e));)
        SHARED_OP("min_element", each, {
               T lo = *a; for (auto i = a; i != e; ++i) lo = *i < lo ? *i : lo;
               auto i = a; while (*i != lo) ++i; keep(i); },
           keep(lib::min_element(a, e));)
        SHARED_OP("minmax_element", each, {
               T lo = *a; T hi = *a; for (auto i = a; i != e; ++i) { lo = *i < lo ? *i : lo; hi = hi < *i ? *i : hi; }
               auto i = a; while (*i != lo) ++i; auto j = e; while (*--j != hi) {} keep(i); keep(j); },
           auto r = lib::minmax_element(a, e); keep(r.first); keep(r.second);)
        SHARED_OP("find_int_miss", each, { while (a != e && *a != 101) ++a; keep(a); }, keep(lib::find(a, e, 101));)
        OP("find_reverse_miss", each, { while (a != e && e[-1] != 101) --e; keep(e); },
           keep(lib::find(std::reverse_iterator(e), std::reverse_iterator(a), 101).base());)
        OP("max_value", each, { T hi = *a; for (; a != e; ++a) hi = hi < *a ? *a : hi; keep(hi); },
           keep(lib::ranges::max(std::ranges::subrange(a, e)));)
        SHARED_OP("count_int", each, { std::ptrdiff_t c = 0; for (; a != e; ++a) c += *a == 7; keep(c); }, keep(lib::count(a, e, 7));)
        OP("inclusive_scan", each, { T s = 0; auto to = (o, ...); for (; a != e; ++a) *to++ = s = static_cast<T>(s + *a); keep(to); },
           keep(lib::inclusive_scan(a, e, (o, ...)));)
        OP("exclusive_scan", each, { T s = 0; auto to = (o, ...); for (; a != e; ++a) { const T x = *a; *to++ = s; s = static_cast<T>(s + x); } keep(to); },
           keep(lib::exclusive_scan(a, e, (o, ...), T{0}));)
        OP("adjacent_difference", each, { auto to = (o, ...); *to = *a; for (std::ptrdiff_t i = 1; i < e - a; ++i) to[i] = static_cast<T>(a[i] - a[i - 1]); keep(to); },
           keep(lib::adjacent_difference(a, e, (o, ...)));)
        // Known operations. The products and sums wrap, as in unsigned code.
        SHARED_OP("reverse_copy", each, { auto to = (o, ...); while (a != e) *to++ = *--e; keep(to); }, keep(lib::reverse_copy(a, e, (o, ...)));)
        SHARED_OP("replace", changing, { for (; a != e; ++a) *a = *a == 7 ? T(8) : *a; keep(a); }, lib::replace(a, e, T(7), T(8)); keep(a);)
        OP("replace_copy_if", each, { auto to = (o, ...); for (; a != e; ++a) *to++ = *a == 7 ? T(8) : *a; keep(to); },
           keep(lib::replace_copy_if(a, e, (o, ...), vibes::equal_to{T(7)}, T(8)));)
        SHARED_OP("iota", each, { auto to = (o, ...); T x = 3; for (std::ptrdiff_t i = 0; i < e - a; ++i) to[i] = x++; keep(to); },
                  auto to = (o, ...); lib::iota(to, to + (e - a), T(3)); keep(to);)
        if constexpr (sizeof(T) >= 4 && std::integral<T>) {
            using U = std::make_unsigned_t<T>;
            const auto u = [](const T* x) { return reinterpret_cast<const U*>(x); };
            SHARED_OP("accumulate", each, { U s = 0; for (; a != e; ++a) s += *u(a); keep(s); }, keep(lib::accumulate(u(a), u(e), U{0}));)
            SHARED_OP("inner_product", each, { U s = 0; for (; a != e; ++a) s += *u(a) * *u(b++); keep(s); },
                      keep(lib::inner_product(u(a), u(e), u(b), U{0}));)
            OP("transform_reduce", each, { U s = 0; for (; a != e; ++a) s += *u(a) * *u(b++); keep(s); },
               keep(lib::transform_reduce(u(a), u(e), u(b), U{0}));)
        }
        const auto other = std::exchange(p.b, p.a);
        SHARED_OP("find_first", each, { const T k = *a; while (a != e && *a != k) ++a; keep(a); }, const T k = *a; keep(lib::find(a, e, k));)
        SHARED_OP("find_middle", each, { const T k = a[(e - a) / 2]; while (a != e && *a != k) ++a; keep(a); },
                  const T k = a[(e - a) / 2]; keep(lib::find(a, e, k));)
        SHARED_OP("transform_plus", each, { auto to = (o, ...); for (; a != e; ++a) *to++ = T(*a + *b++); keep(to); },
                  keep(lib::transform(a, e, b, (o, ...), std::plus<T>{}));)
        SHARED_OP("transform_negate", each, { auto to = (o, ...); for (; a != e; ++a) *to++ = T(-*a); keep(to); },
                  keep(lib::transform(a, e, (o, ...), std::negate<T>{}));)
        SHARED_OP("equal", each, { bool same = true; for (; a != e; ++a) same &= *a == *b++; keep(same); }, keep(lib::equal(a, e, b));)
        SHARED_OP("mismatch", each, { for (; a != e && *a == *b; ++b) ++a; keep(a); }, keep(lib::mismatch(a, e, b).first);)
        SHARED_OP("lexicographical_equal", each, { for (; a != e && *a == *b; ++b) ++a; keep(a); },
           keep(lib::lexicographical_compare(a, e, b, b + (e - a)));)
        p.b = other;
        if constexpr (std::floating_point<T>) {
            const auto square = [](T x) { return (x - 50) * (x - 50); };
            const auto gap = [](T x, T y) { return std::abs(x - y); };
            OP("reduce_square", each, { T s = 0; for (; a != e; ++a) s += square(*a); keep(s); },
               keep(lib::transform_reduce(a, e, T{0}, std::plus<>{}, square));)
            OP("reduce_gap", each, { T s = 0; for (; a != e; ++a, ++b) s += gap(*a, *b); keep(s); },
               keep(lib::transform_reduce(a, e, b, T{0}, std::plus<>{}, gap));)
            const auto larger = [](T x, T y) { return x < y ? y : x; };
            OP("reduce_max", each, { T s = *a; for (; a != e; ++a) s = larger(s, *a); keep(s); },
               keep(lib::reduce(a, e, *a, larger));)
        }
        if constexpr (sizeof(T) == 1) {
            SHARED_OP("find_first_of_8", each, { for (; a != e; ++a) for (int k = 0; k < 8; ++k) if (*a == static_cast<T>(k + 101)) goto done; done: keep(a); },
               T keys[] = {101, 102, 103, 104, 105, 106, 107, 108};
               keep(keys[0]); // not constants to the compiler
               keep(lib::find_first_of(a, e, keys, keys + 8));)
        }
        // Sorted inputs. Even and odd positions differ, so few keys repeat.
        for (std::size_t c = 0; c < p.count; ++c) {
            T* x[] = {p.a.data() + c * p.stride, p.b.data() + c * p.stride};
            for (T* s : x) {
                double v = 1;
                for (std::size_t i = 0; i < n; ++i) s[i] = static_cast<T>(v += 1 + rng() % 3);
                std::sort(s, s + n);
            }
        }
        if constexpr (sizeof(T) >= 4) {
#define SORTED(name, index) BRANCHY_OP(#name, each, { keep(std::name(a, e, b, b + (e - a), (o, ...))); }, \
           sorted<index>(a, e, b, b + (e - a), (o, ...)), keep(lib::name(a, e, b, b + (e - a), (o, ...)));)
            SORTED(merge, 0)
            SORTED(set_union, 1)
            SORTED(set_intersection, 2)
            SORTED(set_difference, 3)
        }
        // Too many keys to learn by heart, picked in no order.
        std::vector<T> keys(1 << 16);
        for (auto& x : keys) x = p.b[rng() % p.count * p.stride + rng() % n];
        const T* const wanted = keys.data();
        std::size_t turn = 0;
        std::size_t* const next = &turn;
        BRANCHY_OP("lower_bound", each, {
               const T key = wanted[++*next & 0xffff]; auto lo = a; auto len = e - a;
               while (len > 1) { const auto h = len / 2; lo += lo[h - 1] < key ? h : 0; len -= h; }
               lo += *lo < key; keep(lo); },
           lower_bound(a, e - a, wanted[++*next & 0xffff]),
           keep(lib::lower_bound(a, e, wanted[++*next & 0xffff]));)
    }
}

void packed() {
    if (!listed(opt.types, "bool")) return;
    for (int n : {8, 64, 100, 1000, 32768, 1 << 20}) {
        std::vector<bool> v(n), none(n);
        std::mt19937 rng(4);
        for (int i = 0; i < n; ++i) v[i] = rng() % 2;
        pool<char> p(1);
        const auto time = [&](const char* op, auto a, auto b) {
            const auto many = [](auto f) { return [f](pool<char>&, std::size_t calls) { while (calls--) f(); }; };
            if (listed(opt.ops, op)) report<char>("bool", op, n, p, {{"std", many(a)}, {"vibes", many(b)}});
        };
        time("count_bits", [&] { keep(v); keep(std::count(v.begin(), v.end(), true)); },
             [&] { keep(v); keep(vibes::count(v.begin(), v.end(), true)); });
        time("find_bit_miss", [&] { keep(none); keep(std::find(none.begin(), none.end(), true)._M_offset); },
             [&] { keep(none); keep(vibes::find(none.begin(), none.end(), true)._M_offset); });
    }
}

} // namespace

int main(int argc, char** argv) {
    for (int i = 1; i + 1 < argc; i += 2) {
        const std::string flag = argv[i], value = argv[i + 1];
        if (flag == "--ops") opt.ops = value;
        else if (flag == "--types") opt.types = value;
        else if (flag == "--sizes") opt.sizes = value;
        else if (flag == "--ms") opt.ms = std::stod(value);
        else if (flag == "--rounds") opt.rounds = std::stoi(value);
        else if (flag == "--seed") opt.seed = static_cast<unsigned>(std::stoul(value));
        else return std::fprintf(stderr, "unknown option %s\n", argv[i]), 2;
    }
    std::puts("op,type,n,impl,ns,ns_min,ns_max");
    run<std::uint8_t>("u8");
    run<std::int16_t>("i16");
    run<int>("i32");
    run<std::int64_t>("i64");
    run<float>("f32");
    run<double>("f64");
    packed();
}
