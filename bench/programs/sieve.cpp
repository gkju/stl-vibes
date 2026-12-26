// Sieve of Eratosthenes on bytes, with a prime count per block.
#include "swap.hpp"
#include <cstdint>
int main() {
    const std::size_t n = 30'000'000, block = 100'000;
    alg::vector<std::uint8_t> composite(n);
    alg::fill(composite.begin(), composite.end(), std::uint8_t{0});
    composite[0] = composite[1] = 1;
    for (std::size_t p = 2; p * p < n; ++p)
        if (!composite[p]) for (std::size_t k = p * p; k < n; k += p) composite[k] = 1;
    alg::vector<std::int64_t> per_block;
    for (std::size_t i = 0; i < n; i += block)
        per_block.push_back(alg::count(composite.begin() + i, composite.begin() + i + block, std::uint8_t{0}));
    auto [lo, hi] = alg::minmax_element(per_block.begin(), per_block.end());
    std::printf("%lld %lld %lld\n", (long long)alg::accumulate(per_block.begin(), per_block.end(), std::int64_t{0}), (long long)*lo, (long long)*hi);
}
