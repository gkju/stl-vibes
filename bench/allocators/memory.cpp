// What the memory system rewards, before anyone lays blocks out for it. x86, Linux.
//
//   memory parallel   ns per random read in 1 GB with 1 to 64 reads in flight, on
//                     pages of 4 KB, 2 MB and 1 GB (if some are reserved)
//   memory dram       8 lines at a distance of 64 bytes to 256 KB, all out of cache and
//                     read at once. Slow distances put them on the same DRAM bank
//   memory pairs      the same with 2 lines, as for one lookup with a key and a value
//   memory sets       the first lines of 4 to 256 blocks of 4 KB, that all start at the
//                     same offset, or each 64 bytes further than the last
//
// A guest system (WSL, a cloud machine) sees huge pages of its own, which the host may
// have put together from small ones. If two runs of dram disagree, that is the case.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <immintrin.h>
#include <numeric>
#include <random>
#include <string_view>
#include <sys/mman.h>
#include <vector>

using u64 = std::uint64_t;
using watch = std::chrono::steady_clock;
static double since(watch::time_point t) { return std::chrono::duration<double, std::nano>(watch::now() - t).count(); }
static volatile u64 sink;
constexpr std::size_t MB = std::size_t{1} << 20;

// Bytes of this process that are on transparent huge pages.
static std::size_t huge_now() {
    std::size_t kb = 0;
    char line[256];
    if (std::FILE* f = std::fopen("/proc/self/smaps_rollup", "r")) {
        while (std::fgets(line, sizeof line, f)) if (std::sscanf(line, "AnonHugePages: %zu", &kb) == 1) break;
        std::fclose(f);
    }
    return kb << 10;
}
enum class page { small, huge, giant };
static char* get(std::size_t bytes, page p) {
    if (p == page::giant) {
        void* m = ::mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_HUGETLB | 30 << MAP_HUGE_SHIFT, -1, 0);
        return m == MAP_FAILED ? nullptr : static_cast<char*>(m);
    }
    char* m = static_cast<char*>(::mmap(nullptr, bytes + 2 * MB, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (m == MAP_FAILED) return nullptr;
    m += (2 * MB - reinterpret_cast<std::uintptr_t>(m) % (2 * MB)) % (2 * MB);
    ::madvise(m, bytes, p == page::huge ? MADV_HUGEPAGE : MADV_NOHUGEPAGE);
    std::memset(m, 1, bytes);
    return m;
}

static void parallel() {
    const std::size_t bytes = 1024 * MB, lines = bytes / 64;
    for (const auto& [p, name] : {std::pair{page::small, "4 KB"}, {page::huge, "2 MB"}, {page::giant, "1 GB"}}) {
        const std::size_t before = huge_now();
        char* const m = get(bytes, p);
        if (!m) { std::printf("%s pages: none\n", name); continue; }
        if (p == page::huge) std::printf("2 MB pages: Linux gave %.0f%%\n", 100.0 * static_cast<double>(huge_now() - before) / static_cast<double>(bytes));
        // Each line holds the number of the next one, in one random round.
        std::vector<std::uint32_t> order(lines);
        std::iota(order.begin(), order.end(), 0u);
        std::shuffle(order.begin(), order.end(), std::mt19937_64(1));
        for (std::size_t i = 0; i < lines; ++i) std::memcpy(m + order[i] * std::size_t{64}, &order[(i + 1) % lines], 4);
        std::printf("%s pages, ns a read:", name);
        for (std::size_t chains = 1; chains <= 64; chains *= 2) {
            std::vector<std::uint32_t> at(chains);
            for (std::size_t i = 0; i < chains; ++i) at[i] = order[i * (lines / chains)];
            const std::size_t rounds = 4'000'000 / (chains < 4 ? 4 : 1) / chains;
            const auto t = watch::now();
            for (std::size_t r = 0; r < rounds; ++r) for (auto& a : at) std::memcpy(&a, m + a * std::size_t{64}, 4);
            const double ns = since(t) / static_cast<double>(rounds * chains);
            std::printf("  %zu at once %.1f", chains, ns);
            sink = std::accumulate(at.begin(), at.end(), u64{0});
        }
        std::puts("");
        ::munmap(m, bytes);
    }
}

template<int N>
static void dram() {
    const std::size_t bytes = 512 * MB;
    char* const m = get(bytes, page::huge);
    if (!m) return;
    std::printf("%.0f%% on huge pages. cycles to read %d lines at once, by the distance between them:\n", 100.0 * static_cast<double>(huge_now()) / static_cast<double>(bytes), N);
    std::mt19937_64 rng(2);
    std::vector<std::size_t> distances{0}; // 0 is N random lines of the same huge page.
    for (std::size_t d = 64; d * N <= 2 * MB; d *= 2) for (const std::size_t e : {d, d + 64, d + d / 2}) if (e % 64 == 0 && e * N <= 2 * MB) distances.push_back(e);
    std::sort(distances.begin(), distances.end());
    distances.erase(std::unique(distances.begin(), distances.end()), distances.end());
    for (const std::size_t d : distances) {
        std::vector<double> times;
        for (int r = 0; r < 20000; ++r) {
            char* const from = m + rng() % (bytes / (2 * MB)) * 2 * MB;
            std::size_t at[N];
            const std::size_t first = rng() % ((2 * MB - d * (N - 1)) / 64) * 64;
            for (int i = 0; i < N; ++i) at[i] = d ? first + static_cast<std::size_t>(i) * d : rng() % (2 * MB / 64) * 64;
            for (const auto a : at) sink = from[a]; // For the TLB.
            for (const auto a : at) _mm_clflush(from + a);
            _mm_mfence();
            unsigned x;
            const u64 t = __rdtscp(&x);
            _mm_lfence();
            u64 s = 0;
            for (const auto a : at) s += static_cast<unsigned char>(from[a]);
            _mm_lfence();
            times.push_back(static_cast<double>(__rdtscp(&x) - t));
            sink = s;
        }
        std::nth_element(times.begin(), times.begin() + 10000, times.end());
        std::printf("  %7zu %6.0f\n", d, times[10000]);
    }
}

static void sets() {
    char* const m = get(4 * MB, page::huge);
    if (!m) return;
    std::puts("ns to read the first line of a block of 4 KB, again and again:");
    for (std::size_t blocks = 4; blocks <= 256; blocks *= 2) {
        double ns[2];
        for (const std::size_t step : {std::size_t{0}, std::size_t{64}}) {
            u64 s = 0;
            const std::size_t rounds = 20'000'000 / blocks;
            const auto t = watch::now();
            for (std::size_t r = 0; r < rounds; ++r) {
                for (std::size_t i = 0; i < blocks; ++i) s += *reinterpret_cast<volatile u64*>(m + i * 4096 + i * step % 4096);
            }
            ns[step != 0] = since(t) / static_cast<double>(rounds * blocks);
            sink = s;
        }
        std::printf("  %4zu blocks: same offset %.2f, staggered %.2f\n", blocks, ns[0], ns[1]);
    }
}

int main(int argc, char** argv) {
    const std::string_view what = argc > 1 ? argv[1] : "";
    if (what == "parallel") parallel();
    else if (what == "dram") dram<8>();
    else if (what == "pairs") dram<2>();
    else if (what == "sets") sets();
    else return std::fputs("memory parallel|dram|pairs|sets\n", stderr), 1;
}
