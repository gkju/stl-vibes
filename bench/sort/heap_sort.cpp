// vibes::heap_sort against vibes::sort, std::sort and two other heaps. 'orders'
// times them on their own, 'fallback' as what vibes::sort does when its pivots are bad.
// Every case prints one CSV row, wins and losses alike.
// usage: heap_sort orders|fallback [type]
// 'worst' hands random keys straight to the fallback and gives it the worst sampled
// pivots there are, so that every other round needs a careful one.
#include "../../tests/sort/deep.hpp"
#include <vibes/heap_sort.hpp>
#include <vibes/sort.hpp>
#include <algorithm>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>
#if !VIBES_SORT_AVX512
#error "needs AVX-512"
#endif

namespace sorting = vibes::detail::sorting;
using clock_type = std::chrono::steady_clock;
// few: eight distinct keys. nearly: ascending with 1% of the keys swapped.
const char* const orders[] = {"random", "few", "equal", "ascending", "descending", "nearly"};

struct std_heapsort {
    template<class O>
    static void sort(typename O::key* keys, std::size_t n) {
        std::make_heap(keys, keys + n, O::before);
        std::sort_heap(keys, keys + n, O::before);
    }
};

// The other way to use vectors in a heap: single keys, but as many children per
// node as a vector has lanes, so that one search finds the last child. The keys up
// to the first cache line are the roots, and the children of key i are line i + 1.
struct wide_heapsort {
    template<class O>
    static std::size_t last_of_line(const typename O::key* line) {
        const auto v = _mm512_load_si512(line);
        auto m = v;
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            ((m = O::last(m, sorting::swap_lanes<typename O::key, (O::lanes >> (I + 1))>(m))), ...);
        }(std::make_index_sequence<std::countr_zero(O::lanes)>{});
        return static_cast<std::size_t>(std::countr_zero(~O::after(m, v)));
    }
    template<class O>
    static void sort(typename O::key* keys, std::size_t n) {
        using T = typename O::key;
        constexpr auto w = O::lanes;
        const auto to_line = (64 - reinterpret_cast<std::uintptr_t>(keys) % 64) % 64 / sizeof(T);
        const auto roots = to_line ? to_line : w;
        const auto children = [&](std::size_t i) { return roots + i * w; };
        const auto place = [&](std::size_t hole, T x, std::size_t size) {
            const auto top = hole;
            for (std::size_t c; (c = children(hole)) < size; ) {
                const auto next = c + w <= size ? c + last_of_line<O>(keys + c)
                                                : static_cast<std::size_t>(std::max_element(keys + c, keys + size, O::before) - keys);
                keys[hole] = keys[next];
                hole = next;
            }
            while (hole != top && hole >= roots) {
                const auto parent = (hole - roots) / w;
                if (parent < top || !O::before(keys[parent], x)) break;
                keys[hole] = keys[parent];
                hole = parent;
            }
            keys[hole] = x;
        };
        for (auto i = n / w + 1; i-- > 0;) if (children(i) < n) place(i, keys[i], n);
        for (auto last = n - 1; last > 0; --last) {
            const auto top = static_cast<std::size_t>(std::max_element(keys, keys + std::min(roots, last + 1), O::before) - keys);
            const T x = keys[last];
            keys[last] = keys[top];
            if (top != last) place(top, x, last);
        }
    }
};

template<class T>
void fill(T* a, std::size_t n, int order, std::mt19937_64& rng) {
    for (std::size_t i = 0; i < n; ++i) {
        const auto r = rng();
        if constexpr (std::is_floating_point_v<T>) a[i] = static_cast<T>(static_cast<std::int64_t>(r)) / 1e6f;
        else a[i] = static_cast<T>(r);
        if (order == 1) a[i] = static_cast<T>(r % 8);
        if (order == 2) a[i] = T(7);
    }
    if (order >= 3) std::sort(a, a + n);
    if (order == 4) std::reverse(a, a + n);
    if (order == 5) for (std::size_t k = 0; k < (n + 50) / 100; ++k) std::swap(a[rng() % n], a[rng() % n]);
}

// Median and quartiles in ns per key. The arrays come from std::vector as they are,
// so long ones start 16 bytes into a cache line. Copying the input is not timed.
template<class T, class F>
void time(const char* suite, const char* type, std::size_t n, const char* order, const char* name,
          const std::vector<T>& source, const std::vector<T>& sorted, std::vector<T>& work, int reps, F sort) {
    std::vector<double> t;
    for (int r = 0; r < reps; ++r) {
        std::copy(source.begin(), source.end(), work.begin());
        const auto start = clock_type::now();
        for (T *p = work.data(), *end = p + work.size(); p != end; p += n) sort(p, p + n);
        asm volatile("" : : "r"(work.data()) : "memory");
        t.push_back(std::chrono::duration<double, std::nano>(clock_type::now() - start).count() / static_cast<double>(work.size()));
        if (r == 0 && work != sorted) std::abort();
    }
    std::sort(t.begin(), t.end());
    std::printf("%s,%s,%zu,%s,%s,%.4f,%.4f,%.4f\n", suite, type, n, order, name, t[reps / 2], t[reps / 4], t[reps - 1 - reps / 4]);
    std::fflush(stdout);
}

// The first key in the order. Finding it reads the whole range, which is timed too.
struct worst_pivots {
    static constexpr std::size_t heap_bytes = sorting::sampled_pivots::heap_bytes;
    template<class O>
    static typename O::key choose(const typename O::key* keys, std::size_t n, sorting::random_bits&) {
        return sorting::scan_bounds<O>(keys, n).first;
    }
};

template<class T, class Fallback>
void quick(T* p, T* q) {
    using O = sorting::order<T, false>;
    sorting::vector_sort<O, Fallback>(p, static_cast<std::size_t>(q - p));
}

template<class T, class Sort>
void alone(T* p, T* q) {
    using O = sorting::order<T, false>;
    Sort::template sort<O>(p, static_cast<std::size_t>(q - p));
}

template<class T>
void by_order(const char* type) {
    std::mt19937_64 rng(1979);
    for (std::size_t n : {16, 64, 256, 300, 1000, 4096, 10'000, 65'536, 100'000, 1'000'000, 1 << 20, 1 << 24}) {
        for (int order = 0; order < 6; ++order) {
            if (n == 1 << 24 && order != 0) continue;
            const std::size_t copies = std::max<std::size_t>(1, 65536 / n);
            std::vector<T> a(copies * n), work(a.size());
            for (std::size_t c = 0; c < copies; ++c) fill(a.data() + c * n, n, order, rng);
            auto sorted = a;
            for (std::size_t c = 0; c < copies; ++c) std::sort(sorted.data() + c * n, sorted.data() + (c + 1) * n);
            const int reps = n == 1 << 24 ? 3 : 9, slow = n >= 1'000'000 ? 1 : 5;
            const auto run = [&](const char* name, int times, auto sort) {
                time("orders", type, n, orders[order], name, a, sorted, work, times, sort);
            };
            run("std_sort", slow, [](T* p, T* q) { std::sort(p, q); });
            run("vqsort", reps, [](T* p, T* q) { vibes::sort(p, q); });
            run("heap", reps, [](T* p, T* q) { vibes::heap_sort(p, q); });
            run("wide_heap", slow, [](T* p, T* q) { alone<T, wide_heapsort>(p, q); });
            run("std_heap", slow, [](T* p, T* q) { alone<T, std_heapsort>(p, q); });
        }
    }
}

// 'deep' keys drive vibes::sort into its fallback with nearly the whole range left.
// 'random' never gets there and shows that the choice costs nothing otherwise.
template<class T>
void fallback(const char* type) {
    std::mt19937_64 rng(1979);
    for (std::size_t n : {1000, 10'000, 100'000, 1'000'000, 1 << 24}) for (int deep = 1; deep >= 0; --deep) {
        const std::size_t copies = std::max<std::size_t>(1, 65536 / n);
        std::vector<T> a, work;
        for (std::size_t c = 0; c < copies; ++c) {
            std::vector<T> part(n);
            if (deep) part = deep_input<T>(n, rng());
            else fill(part.data(), n, 0, rng);
            a.insert(a.end(), part.begin(), part.end());
        }
        work.resize(a.size());
        auto sorted = a;
        for (std::size_t c = 0; c < copies; ++c) std::sort(sorted.data() + c * n, sorted.data() + (c + 1) * n);
        const int reps = n == 1 << 24 ? 3 : 9, slow = n >= 1'000'000 ? 1 : 5;
        const auto run = [&](const char* name, int times, auto sort) {
            time("fallback", type, n, deep ? "deep" : "random", name, a, sorted, work, times, sort);
        };
        run("std_sort", slow, [](T* p, T* q) { std::sort(p, q); });
        run("vqsort+std_heap", deep ? slow : reps, quick<T, std_heapsort>);
        run("vqsort+wide_heap", deep ? slow : reps, quick<T, wide_heapsort>);
        run("vqsort+heap", reps, quick<T, sorting::vector_heapsort>);
        run("vqsort", reps, quick<T, sorting::careful_fallback<>>);
        if (!deep) run("worst", reps, alone<T, sorting::careful_fallback<worst_pivots>>);
    }
}

int main(int argc, char** argv) {
    const std::string suite = argc > 1 ? argv[1] : "", only = argc > 2 ? argv[2] : "";
    const auto run = [&]<class T>(T, const char* type) {
        if (!only.empty() && only != type) return;
        if (suite == "orders") by_order<T>(type);
        if constexpr (sizeof(T) >= 4) if (suite == "fallback") fallback<T>(type);
    };
    run(std::uint16_t{}, "u16");
    run(std::int32_t{}, "i32");
    run(std::int64_t{}, "i64");
    run(float{}, "f32");
    run(double{}, "f64");
}
