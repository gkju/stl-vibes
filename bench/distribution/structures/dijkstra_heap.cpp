// Shortest paths with a binary heap as the queue, which keeps old entries and skips them.
// Written from the description at https://en.wikipedia.org/wiki/Dijkstra%27s_algorithm
#include "../../classic/classic.hpp"
#include <queue>
using Graph = std::vector<std::vector<std::pair<int, int>>>; // neighbour, weight

Graph make(classic::Rng& rng, int n) {
    Graph g(n);
    for (int k = 0; k < 4 * n; ++k) {
        const int a = classic::below(rng, n), b = classic::below(rng, n), w = 1 + classic::below(rng, 1000);
        g[a].push_back({b, w});
        g[b].push_back({a, w});
    }
    return g;
}

std::vector<int> solve(const Graph& g) {
    std::vector<int> dist(g.size(), INT_MAX);
    std::priority_queue<std::pair<int, int>, std::vector<std::pair<int, int>>, std::greater<>> queue;
    dist[0] = 0;
    queue.push({0, 0});
    while (!queue.empty()) {
        const auto [d, v] = queue.top();
        queue.pop();
        if (d != dist[v]) continue; // An old entry.
        for (const auto& [to, w] : g[v]) if (d + w < dist[to]) queue.push({dist[to] = d + w, to});
    }
    return dist;
}
CLASSIC_MAIN
