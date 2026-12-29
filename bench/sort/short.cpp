// vibes::sort against std::sort on short inputs. Prints one CSV row per case.
// usage: short <type> [fixed|mixed|known|fresh|edge|large]...
#include <vibes/sort.hpp>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <vector>
#include <sys/mman.h>
#ifdef VIBES_BEFORE
#include VIBES_BEFORE
#endif

using clock_type = std::chrono::steady_clock;
// few: four distinct keys. nearly: ascending with one pair swapped. mixed: any of the others.
const char* const orders[] = {"random", "few", "equal", "ascending", "descending", "nearly", "mixed"};

template<class T>
void fill(T* a, std::size_t n, int order, std::mt19937_64& rng) {
    if (order == 6) order = static_cast<int>(rng() % 6);
    for (std::size_t i = 0; i < n; ++i) {
        const auto r = rng();
        if constexpr (std::is_floating_point_v<T>) a[i] = static_cast<T>(static_cast<std::int64_t>(r)) / 1e6f;
        else a[i] = static_cast<T>(r);
        if (order == 1) a[i] = static_cast<T>(r % 4);
        if (order == 2) a[i] = T(7);
    }
    if (order >= 3) std::sort(a, a + n);
    if (order == 4) std::reverse(a, a + n);
    if (order == 5) std::swap(a[rng() % n], a[rng() % n]);
}

// Inlined, so that the known suite measures a direct call with a fixed length.
struct by_std { template<class T> [[gnu::always_inline]] static void sort(T* p, T* q) { std::sort(p, q); } };
struct by_vibes { template<class T> [[gnu::always_inline]] static void sort(T* p, T* q) { vibes::sort(p, q); } };
#ifdef VIBES_BEFORE
struct by_before { template<class T> [[gnu::always_inline]] static void sort(T* p, T* q) { before::sort(p, q); } };
#else
using by_before = by_vibes;
#endif

template<class T>
struct input {
    std::vector<T> keys;
    std::vector<unsigned> sizes;
};

// Many arrays back to back, so that neither sizes nor keys can be learnt.
template<class T>
input<T> make(std::size_t low, std::size_t high, int order, std::mt19937_64& rng) {
    input<T> in;
    std::size_t total = 0;
    while (total < 49152 || (in.sizes.size() < 64 && total < 1 << 20)) {
        in.sizes.push_back(static_cast<unsigned>(low + rng() % (high - low + 1)));
        total += in.sizes.back();
    }
    in.keys.resize(total + 64);
    auto p = in.keys.data();
    for (auto n : in.sizes) { fill(p, n, order, rng); p += n; }
    return in;
}

template<class S, class T>
[[gnu::noinline]] double pass(const input<T>& in, std::vector<T>& work) {
    std::copy(in.keys.begin(), in.keys.end(), work.begin());
    const auto start = clock_type::now();
    T* p = work.data();
    for (auto n : in.sizes) { S::sort(p, p + n); p += n; }
    asm volatile("" : : "r"(work.data()) : "memory");
    return std::chrono::duration<double, std::nano>(clock_type::now() - start).count() / static_cast<double>(in.sizes.size());
}

// Write the keys one by one, sort them, then read them one by one, like a program
// that builds a small key. The next array waits for the result of the last.
template<class S, class T>
[[gnu::noinline]] double fresh(const input<T>& in, std::vector<T>&) {
    alignas(64) T a[512];
    std::uint64_t seen = 0, zero = 0;
    asm volatile("" : "+r"(zero)); // only the processor finds out that the next place does not depend on 'seen'
    const auto start = clock_type::now();
    const T* p = in.keys.data();
    for (auto n : in.sizes) {
        for (unsigned i = 0; i < n; ++i) { a[i] = p[i + (seen & zero)]; asm volatile("" : : "r"(a) : "memory"); }
        S::sort(a, a + n);
        asm volatile("" : : "r"(a) : "memory");
        for (unsigned i = 0; i < n; ++i) {
            std::uint64_t bits = 0;
            std::memcpy(&bits, a + i, sizeof(T));
            asm volatile("" : "+r"(bits));
            seen += bits;
        }
        p += n;
    }
    asm volatile("" : : "r"(seen));
    return std::chrono::duration<double, std::nano>(clock_type::now() - start).count() / static_cast<double>(in.sizes.size());
}

// Arrays of N keys, where the compiler knows N.
template<class S, std::size_t N, class T>
[[gnu::noinline]] double known(const input<T>& in, std::vector<T>& work) {
    std::copy(in.keys.begin(), in.keys.end(), work.begin());
    const auto start = clock_type::now();
    T* p = work.data();
    for (std::size_t i = 0; i < in.sizes.size(); ++i) { S::sort(p, p + N); p += N; }
    asm volatile("" : : "r"(work.data()) : "memory");
    return std::chrono::duration<double, std::nano>(clock_type::now() - start).count() / static_cast<double>(in.sizes.size());
}

// Each array ends right before a page that was never touched.
template<class S, class T>
[[gnu::noinline]] double edge(const input<T>& in, std::vector<T>&) {
    static char* pages = [] {
        auto m = static_cast<char*>(mmap(nullptr, 8192, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
        std::memset(m, 1, 4096);
        return m;
    }();
    T* const end = reinterpret_cast<T*>(pages + 4096);
    double total = 0;
    const T* p = in.keys.data();
    for (int rounds = 0; rounds < 64; ++rounds) {
        const auto n = in.sizes[static_cast<unsigned>(rounds)];
        const auto start = clock_type::now();
        for (int k = 0; k < 16; ++k) { std::copy(p, p + n, end - n); asm volatile("" : : : "memory"); S::sort(end - n, end); }
        total += std::chrono::duration<double, std::nano>(clock_type::now() - start).count();
        p += n;
    }
    return total / 1024;
}

template<class T, class F0, class F1, class F2>
void row(const char* type, const char* suite, std::size_t low, std::size_t high, int order, std::mt19937_64& rng, F0 f0, F1 f1, F2 f2) {
    const auto in = make<T>(low, high, order, rng);
    std::vector<T> work(in.keys.size()), other(in.keys.size());
    pass<by_std>(in, work); pass<by_vibes>(in, other);
    if (std::memcmp(work.data(), other.data(), (work.size() - 64) * sizeof(T))) std::abort();
    constexpr int reps = 9;
    std::vector<double> t[3];
    for (int r = 0; r < reps; ++r) for (int k = 0; k < 3; ++k) {
        const int which = (k + r) % 3;
        t[which].push_back(which == 0 ? f0(in, work) : which == 1 ? f1(in, work) : f2(in, work));
    }
    for (auto& v : t) std::sort(v.begin(), v.end());
    std::printf("%s,%s,%zu,%zu,%s,%.2f,%.2f,%.2f,%.3f,%.3f\n", type, suite, low, high, orders[order], t[0][reps / 2], t[1][reps / 2],
                t[2][reps / 2], t[0][reps / 2] / t[2][reps / 2], t[1][reps / 2] / t[2][reps / 2]);
}

template<class T>
void run(const char* type, const std::string& suite) {
    std::mt19937_64 rng(2027);
    const auto sorts = [&](std::size_t low, std::size_t high, int order) {
        row<T>(type, suite.c_str(), low, high, order, rng, pass<by_std, T>, pass<by_before, T>, pass<by_vibes, T>);
    };
    if (suite == "fixed")
        for (std::size_t n : {2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 16, 17, 20, 24, 28, 32, 33, 40, 48, 64, 65, 80, 96, 128, 129, 160, 200, 256, 257, 300, 384, 512, 1000})
            for (int order = 0; order < 7; ++order) sorts(n, n, order);
    if (suite == "large")
        for (std::size_t n : {2048, 4096, 16384, 65536, 262144, 1048576})
            for (int order = 0; order < 6; ++order) sorts(n, n, order);
    if (suite == "mixed")
        for (auto [low, high] : {std::pair<std::size_t, std::size_t>{0, 4}, {2, 3}, {3, 4}, {2, 8}, {2, 16}, {9, 16}, {2, 32}, {17, 32}, {2, 64}, {33, 64}, {2, 128}, {65, 128}, {2, 256}, {129, 256}, {2, 512}, {257, 512}})
            for (int order : {0, 1, 3, 4, 5, 6}) if (low || order == 0) sorts(low, high, order);
    if (suite == "fresh")
        for (auto [low, high] : {std::pair<std::size_t, std::size_t>{2, 2}, {3, 3}, {4, 4}, {3, 4}, {6, 6}, {8, 8}, {2, 8}, {10, 10}, {12, 12}, {16, 16}, {9, 16}, {24, 24}, {32, 32}, {17, 32}, {64, 64}, {33, 64}, {128, 128}})
            for (int order : {0, 3, 4, 6}) row<T>(type, "fresh", low, high, order, rng, fresh<by_std, T>, fresh<by_before, T>, fresh<by_vibes, T>);
    if (suite == "known")
        [&]<std::size_t... N>(std::index_sequence<N...>) {
            for (int order : {0, 3, 4, 6}) (row<T>(type, "known", N, N, order, rng, known<by_std, N, T>, known<by_before, N, T>, known<by_vibes, N, T>), ...);
        }(std::index_sequence<2, 3, 4, 5, 6, 8, 12, 16>{});
    if (suite == "edge")
        for (std::size_t n : {3, 7, 12, 20, 40, 100, 250}) row<T>(type, "edge", n, n, 0, rng, edge<by_std, T>, edge<by_before, T>, edge<by_vibes, T>);
}

int main(int argc, char** argv) {
    for (int i = 2; i < argc; ++i) {
        const std::string type = argv[1], suite = argv[i];
        if (type == "i16") run<std::int16_t>("i16", suite);
        if (type == "u16") run<std::uint16_t>("u16", suite);
        if (type == "i32") run<std::int32_t>("i32", suite);
        if (type == "u32") run<std::uint32_t>("u32", suite);
        if (type == "i64") run<std::int64_t>("i64", suite);
        if (type == "u64") run<std::uint64_t>("u64", suite);
        if (type == "f32") run<float>("f32", suite);
        if (type == "f64") run<double>("f64", suite);
    }
}
