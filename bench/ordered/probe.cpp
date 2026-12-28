// Nanoseconds for a dependent load from 56 MB: about the latency of the L3 on the core group with 96 MB,
// and mostly memory on the one with 32 MB. A virtual machine does not say on which group a CPU runs.
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <sys/mman.h>
int main() {
    constexpr std::uint32_t lines = 56u << 14, stride = 16; // 64-byte lines, an index in each.
    auto* a = static_cast<std::uint32_t*>(std::aligned_alloc(2 << 20, 56u << 20)); madvise(a, 56u << 20, MADV_HUGEPAGE);
    // A full cycle through all lines without a shuffle: x -> 5x + c (mod 2^k) would need a power of two, so step by a prime.
    // The step differs from line to line, so that no prefetcher follows it.
    std::uint64_t s = 1; for (std::uint32_t i = 0; i < lines; ++i) a[i * stride] = i;
    for (std::uint32_t i = lines - 1; i; --i) { s = s * 6364136223846793005u + 1442695040888963407u; auto j = std::uint32_t((s >> 32) * i >> 32), t = a[i * stride]; a[i * stride] = a[j * stride]; a[j * stride] = t; }
    std::uint32_t x = 0; for (std::uint32_t i = 0; i < lines; ++i) x += a[i * stride]; // Everything was used once more.
    x = x & 1 ? 0 : 1; auto t0 = std::chrono::steady_clock::now(); constexpr int n = 200000;
    for (int i = 0; i < n; ++i) x = a[x * stride];
    double ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - t0).count() / n; std::printf("%.1f\n", ns); return x == 0xffffffff;
}
