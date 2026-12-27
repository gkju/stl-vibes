// Minimum spanning forest of a random sparse graph. Uses sort.
// Written from the description at https://en.wikipedia.org/wiki/Kruskal%27s_algorithm
#include "classic.hpp"
#include "union_find.hpp"
struct Edge { int weight, a, b; };
struct Graph { int n; std::vector<Edge> edges; };

Graph make(classic::Rng& rng, int n) {
    Graph g{n, std::vector<Edge>(4 * std::size_t(n))};
    for (auto& e : g.edges) e = {classic::below(rng, 1000000000), classic::below(rng, n), classic::below(rng, n)};
    return g;
}

std::int64_t solve(Graph g) {
    dsa::sort(g.edges.begin(), g.edges.end(), [](const Edge& x, const Edge& y) { return x.weight < y.weight; });
    UnionFind sets(g.n);
    std::int64_t total = 0;
    for (const auto& e : g.edges)
        if (sets.join(e.a, e.b)) total += e.weight;
    return total;
}
CLASSIC_MAIN
