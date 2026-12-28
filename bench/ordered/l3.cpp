// Prints how many nanoseconds a load takes when 64 MB are read in random order.
// On a CPU whose core groups have different L3 caches this tells them apart: the
// 9950X3D has 96 MB on one group and 32 MB on the other. A virtual machine such as
// WSL doesn't show which group a CPU belongs to, and that can change at any time.
#include <chrono>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <utility>
#if __has_include(<sys/mman.h>)
#include <sys/mman.h>
#endif

int main(int argc, char** argv) {
    struct alignas(64) line { std::size_t next; };
    const std::size_t bytes = (argc > 1 ? std::strtoull(argv[1], nullptr, 10) : 64) << 20, n = bytes / sizeof(line);
    constexpr std::size_t huge = std::size_t{1} << 21;
    auto* a = static_cast<line*>(std::aligned_alloc(huge, (bytes + huge - 1) / huge * huge));
    if (!a) return 1;
#ifdef MADV_HUGEPAGE
    madvise(a, bytes, MADV_HUGEPAGE); // Otherwise the time would mostly be for finding pages.
#endif
    for (std::size_t i = 0; i < n; ++i) a[i].next = i;
    std::minstd_rand gen(1);
    for (std::size_t i = n; --i > 0;) std::swap(a[i].next, a[gen() % i].next); // One cycle through all lines.
    std::size_t at = 0;
    double ns = 0;
    for (const std::size_t steps : {n, n / 2}) { // The first round only fills the cache.
        const auto start = std::chrono::steady_clock::now();
        for (std::size_t i = 0; i < steps; ++i) at = a[at].next;
        ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count() / static_cast<double>(steps);
    }
    std::printf("%.1f\n", ns);
    std::free(a);
    return at == n; // Never, but the compiler has to follow the loads.
}
