// Minimum spanning tree of points under Manhattan distance: a sweep finds up to 4n candidate
// edges, then Kruskal's algorithm picks the tree. Uses map and sort.
// The sweep is from KACTL content/geometry/ManhattanMST.h (CC0).
#include "classic.hpp"
#include "union_find.hpp"
struct Point { int x, y; };

std::vector<Point> make(classic::Rng& rng, int n) {
    std::vector<Point> v(n);
    for (auto& p : v) p = {classic::below(rng, 100000000), classic::below(rng, 100000000)};
    return v;
}

std::int64_t solve(std::vector<Point> ps) {
    const int n = int(ps.size());
    std::vector<int> id(n);
    std::iota(id.begin(), id.end(), 0);
    std::vector<std::array<int, 3>> edges;
    for (int k = 0; k < 4; ++k) {
        dsa::sort(id.begin(), id.end(), [&](int i, int j) { return ps[i].x - ps[j].x < ps[j].y - ps[i].y; });
        dsa::map<int, int> sweep;
        for (int i : id) {
            for (auto it = sweep.lower_bound(-ps[i].y); it != sweep.end(); sweep.erase(it++)) {
                const int j = (*it).second;
                const int dx = ps[i].x - ps[j].x, dy = ps[i].y - ps[j].y;
                if (dy > dx) break;
                edges.push_back({dy + dx, i, j});
            }
            sweep[-ps[i].y] = i;
        }
        for (Point& p : ps)
            if (k & 1) p.x = -p.x;
            else std::swap(p.x, p.y);
    }
    dsa::sort(edges.begin(), edges.end());
    UnionFind sets(n);
    std::int64_t total = 0;
    for (const auto& [w, a, b] : edges)
        if (sets.join(a, b)) total += w;
    return total;
}
CLASSIC_MAIN
