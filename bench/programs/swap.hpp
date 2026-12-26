#pragma once
// One source, several libraries. IMPL selects what `alg::` and `alg::vector` mean:
//   0 std   1 plain loops (std where bench/loops.hpp has none)   2 vibes algorithms
//   3 vibes algorithms and vibes::vector
// ALG_PROFILE wraps every call in a timestamp pair and prints the share of the run to stderr.
#include <algorithm>
#include <cstdio>
#include <functional>
#include <numeric>
#include <vector>
#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include <vibes/vector.hpp>
#include "../loops.hpp"
#ifndef IMPL
#define IMPL 0
#endif

namespace base {
#if IMPL >= 2
using namespace vibes;
#else
using std::find; using std::find_if; using std::count; using std::count_if; using std::accumulate;
using std::min_element; using std::max_element; using std::minmax_element; using std::mismatch;
using std::equal; using std::adjacent_find; using std::copy_if; using std::remove_copy;
using std::unique; using std::fill; using std::iota; using std::inner_product; using std::transform;
using std::remove; using std::replace; using std::copy; using std::remove_if; using std::unique_copy;
#endif
#if IMPL == 1
namespace pick {
template<class I> auto minmax_element(I a, I b) { return loop::minmax_element(a, b); }
template<class I> I min_element(I a, I b) { return loop::min_element(a, b); }
template<class I> I max_element(I a, I b) { return loop::max_element(a, b); }
template<class I, class T> I find(I a, I b, T v) { return loop::find(a, b, v); }
template<class I, class T> auto count(I a, I b, T v) { return loop::count(a, b, v); }
template<class I, class P> auto count_if(I a, I b, P p) { return loop::count_if(a, b, p); }
template<class I, class T> T accumulate(I a, I b, T v) { return loop::accumulate(a, b, v); }
template<class I, class J> auto mismatch(I a, I b, J c) { return loop::mismatch(a, b, c); }
template<class I, class O, class P> O copy_if(I a, I b, O o, P p) { return loop::copy_if(a, b, o, p); }
}
#endif
} // namespace base

namespace alg {
#if IMPL == 3
using vibes::vector;
#else
using std::vector;
#endif

#ifdef ALG_PROFILE
#include <x86intrin.h>
inline unsigned long long ticks = 0, calls = 0, cost = 0;
inline unsigned long long now() { unsigned a; return __rdtscp(&a); }
struct Report {
    unsigned long long start;
    Report() {
        cost = ~0ull;
        for (int i = 0; i < 1000; ++i) { auto a = now(), b = now(); cost = std::min(cost, b - a); }
        start = now();
    }
    ~Report() {
        const double total = double(now() - start), own = double(ticks) - double(calls) * double(cost);
        std::fprintf(stderr, "share %.2f%% calls %llu\n", 100 * own / total, calls);
    }
};
inline Report report;
struct Timer { unsigned long long t = now(); ~Timer() { ticks += now() - t; ++calls; } };
#define ALG_TIMER Timer timer;
#else
#define ALG_TIMER
#endif
#if IMPL == 1
#define ALG_LOOP(name) namespace impl_##name { using base::pick::name; }
#define ALG_STD(name) namespace impl_##name { using base::name; }
#else
#define ALG_LOOP(name) namespace impl_##name { using base::name; }
#define ALG_STD(name) ALG_LOOP(name)
#endif
#define ALG_FN(name) template<class... A> [[gnu::always_inline]] inline decltype(auto) name(A&&... a) { \
    ALG_TIMER return impl_##name::name(std::forward<A>(a)...); }
#define ALG_BOTH(kind, name) kind(name) ALG_FN(name)
ALG_BOTH(ALG_LOOP, find) ALG_BOTH(ALG_LOOP, count) ALG_BOTH(ALG_LOOP, count_if)
ALG_BOTH(ALG_LOOP, accumulate) ALG_BOTH(ALG_LOOP, min_element) ALG_BOTH(ALG_LOOP, max_element)
ALG_BOTH(ALG_LOOP, minmax_element) ALG_BOTH(ALG_LOOP, mismatch) ALG_BOTH(ALG_LOOP, copy_if)
ALG_BOTH(ALG_STD, fill) ALG_BOTH(ALG_STD, iota) ALG_BOTH(ALG_STD, inner_product)
ALG_BOTH(ALG_STD, transform) ALG_BOTH(ALG_STD, unique) ALG_BOTH(ALG_STD, remove)
ALG_BOTH(ALG_STD, replace) ALG_BOTH(ALG_STD, find_if) ALG_BOTH(ALG_STD, equal)
} // namespace alg

// Whole input file as elements of T.
template<class T>
alg::vector<T> read_all(const char* path) {
    std::FILE* f = std::fopen(path, "rb");
    if (!f) { std::perror(path); std::exit(2); }
    std::fseek(f, 0, SEEK_END);
    alg::vector<T> data(std::size_t(std::ftell(f)) / sizeof(T));
    std::rewind(f);
    if (std::fread(data.data(), sizeof(T), data.size(), f) != data.size()) std::exit(2);
    std::fclose(f);
    return data;
}
