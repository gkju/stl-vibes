// vibes::samplesort and vibes::parallel_sort against vibes::sort, std::sort and,
// if its headers are on the include path, EASTL.
// Every case prints one CSV row, wins and losses alike.
// usage: samplesort single|threads|orders|classify [type]
#include <vibes/parallel_sort.hpp>
#include <vibes/samplesort.hpp>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <type_traits>
#include <vector>
#if __has_include(<EASTL/sort.h>)
#include <EASTL/sort.h>
#define WITH_EASTL 1
#endif

using clock_type = std::chrono::steady_clock;
// few: eight distinct keys. nearly: ascending with 1% of the keys swapped.
const char* const orders[] = {"random", "few", "equal", "ascending", "descending", "nearly"};

template<class T>
std::vector<T> input(std::size_t n, int order) {
    std::mt19937_64 rng(1979);
    std::vector<T> a(n);
    for (auto& x : a) {
        const auto r = rng();
        if constexpr (std::is_floating_point_v<T>) x = static_cast<T>(static_cast<std::int64_t>(r)) / 1e6f;
        else x = static_cast<T>(r);
        if (order == 1) x = static_cast<T>(r % 8);
        if (order == 2) x = T(7);
    }
    if (order >= 3) vibes::parallel_sort(a.begin(), a.end());
    if (order == 4) std::reverse(a.begin(), a.end());
    if (order == 5) for (std::size_t k = 0; k < n / 100; ++k) std::swap(a[rng() % n], a[rng() % n]);
    return a;
}

struct summary { double low, mid, high; };

// Median and quartiles in ns per key. Copying the input back is not timed. The
// keys start on a cache line and initialised padding follows them, because
// stores that reach into a page nobody has written to are slow.
template<class T, class F>
summary time(const std::vector<T>& source, const std::vector<T>& sorted, std::vector<T>& work, int reps, F sort) {
    constexpr std::size_t line = 64 / sizeof(T);
    const auto n = source.size();
    work.resize(n + 2 * line);
    T* const keys = work.data() + (line - reinterpret_cast<std::uintptr_t>(work.data()) / sizeof(T) % line) % line;
    std::vector<double> t;
    for (int r = 0; r < reps; ++r) {
        std::copy(source.begin(), source.end(), keys);
        const auto start = clock_type::now();
        sort(keys, keys + n);
        t.push_back(std::chrono::duration<double, std::nano>(clock_type::now() - start).count() / static_cast<double>(n));
        if (r == 0 && !std::equal(sorted.begin(), sorted.end(), keys)) std::abort();
    }
    std::sort(t.begin(), t.end());
    return {t[reps / 4], t[reps / 2], t[reps - 1 - reps / 4]};
}

const auto with_std = [](auto* p, auto* q) { std::sort(p, q); };
const auto with_quick = [](auto* p, auto* q) { vibes::sort(p, q); };
#if WITH_EASTL
const auto with_eastl = [](auto* p, auto* q) { eastl::sort(p, q); };

// eastl::radix_sort reads unsigned keys, so flip the sign bit. It needs a second
// array of the same size, which is allocated outside the timed part.
template<class T>
struct radix_key {
    using radix_type = std::make_unsigned_t<T>;
    radix_type operator()(T x) const { return static_cast<radix_type>(x) ^ radix_type{1} << (8 * sizeof(T) - 1); }
};
#endif
const auto with_sample = [](auto* p, auto* q) { vibes::samplesort(p, q); };

template<class T>
void row(const char* suite, const char* type, std::size_t n, const char* order, const char* sort, std::size_t threads, summary s) {
    std::printf("%s,%s,%zu,%s,%s,%zu,%.4f,%.4f,%.4f\n", suite, type, n, order, sort, threads, s.mid, s.low, s.high);
    std::fflush(stdout);
}

// std::sort and EASTL, which take seconds on the largest inputs.
template<class T>
void baselines(const char* suite, const char* type, const char* order, const std::vector<T>& a, const std::vector<T>& sorted,
               std::vector<T>& work, int reps) {
    row<T>(suite, type, a.size(), order, "std", 1, time(a, sorted, work, reps, with_std));
#if WITH_EASTL
    row<T>(suite, type, a.size(), order, "eastl", 1, time(a, sorted, work, reps, with_eastl));
    if constexpr (std::is_integral_v<T>) {
        std::vector<T> buffer(a.size());
        row<T>(suite, type, a.size(), order, "eastl_radix", 1, time(a, sorted, work, reps, [&](T* p, T* q) {
            eastl::radix_sort<T*, radix_key<T>>(p, q, buffer.data());
        }));
    }
#endif
}

template<class T>
void single(const char* type) {
    for (int log : {17, 18, 19, 20, 22, 24, 26, 28}) {
        if (log == 28 && sizeof(T) == 8) continue;
        const std::size_t n = std::size_t{1} << log;
        const auto a = input<T>(n, 0);
        auto sorted = a;
        std::vector<T> work;
        vibes::parallel_sort(sorted.begin(), sorted.end());
        const int reps = log < 24 ? 9 : log < 28 ? 5 : 3;
        if (log <= 24) baselines<T>("single", type, "random", a, sorted, work, log < 24 ? 3 : 1);
        row<T>("single", type, n, "random", "vqsort", 1, time(a, sorted, work, reps, with_quick));
        row<T>("single", type, n, "random", "samplesort", 1, time(a, sorted, work, reps, with_sample));
    }
}

template<class T>
void threads(const char* type) {
    for (int log : {20, 22, 24, 26, 28}) {
        if (log == 28 && sizeof(T) == 8) continue;
        const std::size_t n = std::size_t{1} << log;
        const auto a = input<T>(n, 0);
        auto sorted = a;
        std::vector<T> work;
        vibes::parallel_sort(sorted.begin(), sorted.end());
        const int reps = log < 24 ? 15 : log < 28 ? 7 : 3;
        row<T>("threads", type, n, "random", "vqsort", 1, time(a, sorted, work, log < 28 ? 5 : 1, with_quick));
        for (std::size_t t : {1, 2, 4, 8, 16, 32})
            row<T>("threads", type, n, "random", "parallel", t, time(a, sorted, work, reps, [t](T* p, T* q) {
                vibes::parallel_sort(p, q, std::less<>{}, t);
            }));
    }
}

template<class T>
void by_order(const char* type) {
    for (int log : {20, 24}) for (int order = 0; order < 6; ++order) {
        const std::size_t n = std::size_t{1} << log;
        const auto a = input<T>(n, order);
        auto sorted = a;
        std::vector<T> work;
        std::sort(sorted.begin(), sorted.end());
        const int reps = log == 20 ? 9 : 5;
        baselines<T>("orders", type, orders[order], a, sorted, work, log == 20 ? 3 : 1);
        row<T>("orders", type, n, orders[order], "vqsort", 1, time(a, sorted, work, reps, with_quick));
        row<T>("orders", type, n, orders[order], "samplesort", 1, time(a, sorted, work, reps, with_sample));
        row<T>("orders", type, n, orders[order], "parallel", 16, time(a, sorted, work, reps, [](T* p, T* q) {
            vibes::parallel_sort(p, q, std::less<>{}, 16);
        }));
    }
}

#if VIBES_SORT_AVX512
// Only finding the bucket of each of 2^16 random keys, with the vectorised tree
// and with the branchless scalar loop of the paper, eight keys at a time.
template<class T>
void classify(const char* type) {
    using namespace vibes::detail::sorting;
    using O = order<T, false>;
    constexpr std::size_t n = 1 << 16;
    const auto a = input<T>(n, 0);
    const auto work = std::make_unique<workspace<T>>();
    const auto measure = [](auto f) {
        std::vector<double> t;
        for (int r = 0; r < 101; ++r) {
            const auto start = clock_type::now();
            f();
            t.push_back(std::chrono::duration<double, std::nano>(clock_type::now() - start).count() / n);
        }
        std::sort(t.begin(), t.end());
        return summary{t[25], t[50], t[75]};
    };
    for (int log : {4, 6, 8}) {
        classifier<O> c;
        choose_splitters<O>(a.data(), n, log, c, *work);
        std::vector<std::uint16_t> scalar(n), vector(n);
        const auto s = measure([&] {
            [&]<int... L>(std::integer_sequence<int, L...>) {
                const auto walk = [&](auto depth) {
                    if (depth() != c.log) return;
                    for (std::size_t i = 0; i < n; i += 8) {
                        std::size_t node[8] = {1, 1, 1, 1, 1, 1, 1, 1};
                        for (int level = 0; level < depth(); ++level)
                            for (std::size_t j = 0; j < 8; ++j) node[j] = 2 * node[j] + (c.tree[node[j]] < a[i + j]);
                        for (std::size_t j = 0; j < 8; ++j) scalar[i + j] = static_cast<std::uint16_t>(node[j] - (std::size_t{1} << depth()));
                    }
                };
                (walk(std::integral_constant<int, L + 1>{}), ...);
            }(std::make_integer_sequence<int, max_log_buckets>{});
            asm volatile("" : : "r"(scalar.data()) : "memory");
        });
        const auto v = measure([&] {
            c.dispatch([&](auto depth, auto equal) {
                for (std::size_t i = 0; i < n; i += O::lanes) {
                    const auto b = c.template classify<depth(), equal()>(_mm512_loadu_si512(a.data() + i));
                    if constexpr (sizeof(T) == 4) _mm256_storeu_si256(reinterpret_cast<__m256i*>(vector.data() + i), _mm512_cvtepi32_epi16(b));
                    else _mm_storeu_si128(reinterpret_cast<__m128i*>(vector.data() + i), _mm512_cvtepi64_epi16(b));
                }
                return 0;
            });
            asm volatile("" : : "r"(vector.data()) : "memory");
        });
        if (scalar != vector) std::abort();
        const auto name = std::to_string(1 << log) + " buckets";
        row<T>("classify", type, n, name.c_str(), "scalar", 1, s);
        row<T>("classify", type, n, name.c_str(), "vector", 1, v);
    }
}
#endif

int main(int argc, char** argv) {
    const std::string suite = argc > 1 ? argv[1] : "", only = argc > 2 ? argv[2] : "";
    const auto run = [&]<class T>(T, const char* type) {
        if (!only.empty() && only != type) return;
        if (suite == "single") single<T>(type);
        if (suite == "threads") threads<T>(type);
        if (suite == "orders") by_order<T>(type);
#if VIBES_SORT_AVX512
        if (suite == "classify") classify<T>(type);
#endif
    };
    run(std::int32_t{}, "i32");
    run(std::int64_t{}, "i64");
    run(float{}, "f32");
    run(double{}, "f64");
}
