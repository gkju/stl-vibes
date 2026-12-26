// Repeated BFS over a random sparse graph. Mostly push_back, fill and random access.
#include "swap.hpp"
#include <cstdint>
int main() {
    const int n = 200'000, degree = 6;
    alg::vector<alg::vector<int>> adj(n);
    std::uint32_t r = 7; const auto next = [&] { r ^= r << 13; r ^= r >> 17; r ^= r << 5; return int(r % n); };
    for (int e = 0; e < n * degree / 2; ++e) { const int a = next(), b = next(); adj[a].push_back(b); adj[b].push_back(a); }
    alg::vector<int> dist(n); std::int64_t digest = 0;
    for (int s = 0; s < 8; ++s) {
        alg::fill(dist.begin(), dist.end(), -1);
        alg::vector<int> queue; queue.push_back(s); dist[s] = 0;
        for (std::size_t i = 0; i < queue.size(); ++i)
            for (int v : adj[queue[i]]) if (dist[v] < 0) dist[v] = dist[queue[i]] + 1, queue.push_back(v);
        digest += alg::accumulate(dist.begin(), dist.end(), std::int64_t{0}) + *alg::max_element(dist.begin(), dist.end())
                + alg::count(dist.begin(), dist.end(), -1);
    }
    std::printf("%lld\n", (long long)digest);
}
