// Dense Prim MST: pick the nearest vertex with min_element, relax the rest.
#include "swap.hpp"
#include <climits>
#include <cstdint>
int main() {
    const int n = 12000;
    alg::vector<int> x(n), y(n), dist(n, INT_MAX - 1);
    std::uint32_t r = 1979; const auto next = [&] { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return int(r % 100000); };
    for (int i = 0; i < n; ++i) x[i] = next(), y[i] = next();
    std::int64_t total = 0; int at = 0;
    alg::vector<std::uint8_t> done(n);
    for (int step = 1; step < n; ++step) {
        done[at] = 1; dist[at] = INT_MAX;
        const int ax = x[at], ay = y[at];
        for (int i = 0; i < n; ++i) {
            const int d = std::abs(x[i] - ax) + std::abs(y[i] - ay);
            if (!done[i] && d < dist[i]) dist[i] = d;
        }
        at = int(alg::min_element(dist.begin(), dist.end()) - dist.begin());
        total += dist[at];
    }
    std::printf("%lld\n", (long long)total);
}
