// vibes::sort against std::sort across key types, sizes and input orders.
// Every case prints one CSV row, wins and losses alike. usage: sort <out.csv>
#include <vibes/sort.hpp>
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

using clock_type = std::chrono::steady_clock;
// few: eight distinct keys. nearly: ascending with 1% of the keys swapped.
const char* const orders[] = {"random", "few", "equal", "ascending", "descending", "nearly"};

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

// Time only the sort. A pool of different arrays keeps short inputs from being
// learnt by the branch predictor, and each pass starts from a fresh copy.
template<class T, class F>
double pass(const std::vector<T>& source, std::vector<T>& work, std::size_t n, F sort) {
    std::copy(source.begin(), source.end(), work.begin());
    const auto start = clock_type::now();
    for (T *p = work.data(), *end = p + work.size(); p != end; p += n) sort(p, p + n);
    asm volatile("" : : "r"(work.data()) : "memory");
    return std::chrono::duration<double, std::nano>(clock_type::now() - start).count() / static_cast<double>(work.size());
}

template<class T>
void run(std::FILE* out, const char* type) {
    std::mt19937_64 rng(1979);
    for (std::size_t n : {2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128, 200, 256, 257, 384, 512, 1024, 4096, 16384, 65536, 1 << 20, 1 << 24}) {
        for (int order = 0; order < 6; ++order) {
            if (n == 1 << 24 && (order != 0 || sizeof(T) == 2)) continue;
            const std::size_t copies = std::max<std::size_t>(1, 65536 / n);
            std::vector<T> source(copies * n), a(source.size()), b(source.size());
            for (std::size_t c = 0; c < copies; ++c) fill(source.data() + c * n, n, order, rng);
            const auto with_std = [](T* p, T* q) { std::sort(p, q); };
            const auto with_vibes = [](T* p, T* q) { vibes::sort(p, q); };
            pass(source, a, n, with_std);
            pass(source, b, n, with_vibes);
            if (a != b) std::abort();
            const int reps = n == 1 << 24 ? 3 : 7;
            std::vector<double> s, v;
            for (int r = 0; r < reps; ++r) {
                if (r % 2) s.push_back(pass(source, a, n, with_std));
                v.push_back(pass(source, b, n, with_vibes));
                if (r % 2 == 0) s.push_back(pass(source, a, n, with_std));
            }
            std::sort(s.begin(), s.end());
            std::sort(v.begin(), v.end());
            const auto mid = reps / 2, lo = reps / 4, hi = reps - 1 - reps / 4;
            std::fprintf(out, "%s,%zu,%s,%.4f,%.4f,%.3f,%.4f,%.4f,%.4f,%.4f\n", type, n, orders[order],
                         s[mid], v[mid], s[mid] / v[mid], s[lo], s[hi], v[lo], v[hi]);
        }
    }
}

int main(int argc, char** argv) {
    auto out = argc > 1 ? std::fopen(argv[1], "w") : stdout;
    if (!out) return 1;
    std::fputs("type,n,order,std_ns_per_key,vibes_ns_per_key,speedup,std_q1,std_q3,vibes_q1,vibes_q3\n", out);
    run<std::uint16_t>(out, "u16");
    run<std::int32_t>(out, "i32");
    run<std::int64_t>(out, "i64");
    run<float>(out, "f32");
    run<double>(out, "f64");
    if (out != stdout) std::fclose(out);
}
