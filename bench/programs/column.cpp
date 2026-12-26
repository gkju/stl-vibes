// Column-store style queries: selective filters, then aggregates of the survivors.
#include "swap.hpp"
#include <cstdint>
int main(int, char** argv) {
    auto col = read_all<std::uint32_t>(argv[1]);
    alg::vector<std::uint32_t> kept(col.size());
    std::uint64_t digest = 0;
    for (std::uint32_t limit : {1'000u, 50'000u, 250'000u, 500'000u, 900'000u}) {
        const vibes::less_than<std::uint32_t> pred{limit};
        const auto n = alg::count_if(col.begin(), col.end(), pred);
        const auto end = alg::copy_if(col.begin(), col.end(), kept.begin(), pred);
        const auto sum = alg::accumulate(kept.begin(), end, std::uint64_t{0});
        const auto [lo, hi] = alg::minmax_element(kept.begin(), end);
        digest = digest * 1000003 + n + sum + *lo + *hi + (hi - kept.begin());
    }
    std::printf("%llu\n", (unsigned long long)digest);
}
