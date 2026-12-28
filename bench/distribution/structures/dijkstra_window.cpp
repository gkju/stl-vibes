// Shortest paths with window_set as the queue. The rest is ../../classic/dijkstra.cpp.
// Written from the description at https://en.wikipedia.org/wiki/Dijkstra%27s_algorithm
#include "../../classic/classic.hpp"
#include "window.hpp"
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
    fronts::window_set queue; // distance, vertex
    dist[0] = 0;
    queue.insert({0, 0});
    while (!queue.empty()) {
        const int v = (*queue.begin()).second;
        queue.erase(queue.begin());
        for (const auto& [to, w] : g[v]) {
            if (dist[v] + w >= dist[to]) continue;
            if (dist[to] != INT_MAX) queue.erase({dist[to], to});
            dist[to] = dist[v] + w;
            queue.insert({dist[to], to});
        }
    }
    return dist;
}
CLASSIC_MAIN
