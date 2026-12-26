// min_element across types, sizes, data orders, minimum positions and alignment.
// Every case prints one CSV row, wins and losses alike. usage: extrema <out.csv> small|large
// Define VIBES_BEFORE as a quoted header with before::min_element to time an older version too.
#include <vibes/algorithm.hpp>
#include "loops.hpp"
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <random>
#include <string>
#include <vector>
#ifdef VIBES_BEFORE
#include VIBES_BEFORE
#endif

using clock_type = std::chrono::steady_clock;
// first, middle, last: one planted minimum. few: many ties. noise: full-width random values.
const char* const orders[] = {"noise", "few", "equal", "first", "middle", "last", "ascending", "descending"};

template<class T>
void fill(T* a, std::size_t n, int order, std::minstd_rand& rng) {
    using lim = std::numeric_limits<T>;
    for (std::size_t i = 0; i < n; ++i) {
        const auto r = (std::uint64_t(rng()) << 32) ^ (std::uint64_t(rng()) << 11) ^ rng();
        a[i] = order == 0 ? T(r) : order == 1 ? T(1 + r % 8) : order == 2 ? T(7) : T(1 + r % 100);
        // Spread the whole range evenly, so 8-bit types rise in long steps.
        const auto step = T(lim::min() + T((long double)(i) / n * 100));
        if (order == 6) a[i] = step;
        if (order == 7) a[n - 1 - i] = step;
    }
    if (order == 3) a[0] = 0;
    if (order == 4) a[n / 2] = 0;
    if (order == 5) a[n - 1] = 0;
}

template<class T, class F>
double once(const std::vector<T*>& in, std::size_t n, long calls, F f) {
    const auto start = clock_type::now();
    for (long c = 0; c < calls; ++c) {
        const T* a = in[c % in.size()];
        asm volatile("" : "+r"(a) : : "memory");
        const T* r = f(a, a + n);
        asm volatile("" : : "r"(r));
    }
    return std::chrono::duration<double, std::nano>(clock_type::now() - start).count() / calls;
}

template<class T>
void run(std::FILE* out, const char* type, bool large) {
    std::vector<std::size_t> bytes{64, 96, 128, 256, 512, 1024, 2048, 4096, 8192, 12288, 32768, 65536, 262144, 1 << 20};
    if (large) bytes = {std::size_t(8) << 20, std::size_t(48) << 20, std::size_t(256) << 20};
    std::minstd_rand rng(1979);
    std::vector<T> store((large ? bytes.back() : (std::size_t(2) << 20)) / sizeof(T) + 256 / sizeof(T));
    auto base = store.data();
    while (reinterpret_cast<std::uintptr_t>(base) % 64) ++base;
    std::vector<std::size_t> counts{1, 4};
    if (large) counts.clear();
    for (auto b : bytes) counts.push_back(b / sizeof(T));
    for (int order = 0; order < 8; ++order) {
        if (large && order != 0 && order != 5 && order != 7) continue;
        for (int offset = 0; offset < (large ? 1 : 2); ++offset) for (auto n : counts) {
            // Small inputs rotate through different arrays, so branches cannot learn one answer.
            const std::size_t copies = large ? 1 : std::min<std::size_t>(32, std::max<std::size_t>(1, (std::size_t(1) << 18) / (n * sizeof(T) + 128)));
            const std::size_t pitch = (n * sizeof(T) + 64 + 63) / 64 * 64 / sizeof(T);
            std::vector<T*> in;
            for (std::size_t c = 0; c < copies; ++c) { in.push_back(base + c * pitch + offset); fill(in.back(), n, order, rng); }
            const auto with_std = [](auto a, auto b) { return std::min_element(a, b); };
            const auto with_loop = [](auto a, auto b) { return loop::min_element(a, b); };
            const auto with_vibes = [](auto a, auto b) { return vibes::min_element(a, b); };
#ifdef VIBES_BEFORE
            const auto with_before = [](auto a, auto b) { return before::min_element(a, b); };
#else
            const auto with_before = with_vibes;
#endif
            for (auto a : in) if (with_vibes(a, a + n) != with_std(a, a + n) || with_loop(a, a + n) != with_std(a, a + n) || with_before(a, a + n) != with_std(a, a + n)) std::abort();
            const bool scalar = !large;  // std is scalar and slow, so skip it on the large inputs
            const double guess = once(in, n, 8, with_vibes);
            const long calls = std::max(1L, long((large ? 2e6 : 1.5e5) / std::max(guess, 1.0)));
            const int reps = large ? 5 : 7;
            std::vector<double> t[4];
            for (int r = 0; r < reps; ++r) for (int k = 0; k < 4; ++k) {
                const int which = (k + r) % 4;
                if (which == 0 && scalar) t[0].push_back(once(in, n, std::max(1L, calls / 8), with_std));
                if (which == 1) t[1].push_back(once(in, n, calls, with_loop));
                if (which == 2) t[2].push_back(once(in, n, calls, with_before));
                if (which == 3) t[3].push_back(once(in, n, calls, with_vibes));
            }
            double med[4]{}, low[4]{}, high[4]{};
            for (int k = 0; k < 4; ++k) if (!t[k].empty()) { std::sort(t[k].begin(), t[k].end()); med[k] = t[k][t[k].size() / 2]; low[k] = t[k][1]; high[k] = t[k][t[k].size() - 2]; }
            std::fprintf(out, "%s,%zu,%zu,%s,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n", type, n, n * sizeof(T), orders[order], offset,
                         med[0], med[1], med[2], med[3], low[1], high[1], low[3], high[3]);
        }
    }
}

int main(int, char** argv) {
    const bool large = !std::strcmp(argv[2], "large");
    auto out = std::fopen(argv[1], "w");
    std::fputs("type,n,bytes,order,offset,std_ns,loop_ns,before_ns,vibes_ns,loop_low,loop_high,vibes_low,vibes_high\n", out);
    run<std::uint8_t>(out, "u8", large); run<std::int8_t>(out, "i8", large);
    run<std::uint16_t>(out, "u16", large); run<std::int16_t>(out, "i16", large);
    run<std::uint32_t>(out, "u32", large); run<std::int32_t>(out, "i32", large);
    run<std::uint64_t>(out, "u64", large); run<std::int64_t>(out, "i64", large);
    std::fclose(out);
}
