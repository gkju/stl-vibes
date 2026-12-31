// Shortest paths with a priority queue. It can't decrease a distance, so a vertex is pushed
// again when it gets closer, and the outdated entry is skipped later. Uses priority_queue.
// Written from the description at https://en.wikipedia.org/wiki/Dijkstra%27s_algorithm
#include "classic.hpp"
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
    using Entry = std::pair<int, int>; // distance, vertex
    dsa::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
    dist[0] = 0;
    queue.push({0, 0});
    while (!queue.empty()) {
        const auto [d, v] = queue.top();
        queue.pop();
        if (d > dist[v]) continue;
        for (const auto& [to, w] : g[v]) {
            if (d + w >= dist[to]) continue;
            dist[to] = d + w;
            queue.push({dist[to], to});
        }
    }
    return dist;
}
CLASSIC_MAIN
