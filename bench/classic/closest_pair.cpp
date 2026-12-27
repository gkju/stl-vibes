// Closest pair of points by sweep line. Uses set and sort.
// From KACTL content/geometry/ClosestPair.h (CC0). Returns the squared distance only.
#include "classic.hpp"
struct Point {
    std::int64_t x, y;
    bool operator<(const Point& p) const { return x != p.x ? x < p.x : y < p.y; }
};

std::vector<Point> make(classic::Rng& rng, int n) {
    std::vector<Point> v(n);
    for (auto& p : v) p = {classic::below(rng, 1000000000), classic::below(rng, 1000000000)};
    return v;
}

std::int64_t solve(std::vector<Point> v) {
    dsa::set<Point> s;
    dsa::sort(v.begin(), v.end(), [](const Point& a, const Point& b) { return a.y < b.y; });
    std::int64_t best = LLONG_MAX;
    std::size_t j = 0;
    for (const Point& p : v) {
        const auto d = 1 + std::int64_t(std::sqrt(double(best)));
        while (v[j].y <= p.y - d) s.erase(v[j++]);
        auto lo = s.lower_bound({p.x - d, p.y}), hi = s.upper_bound({p.x + d, p.y});
        for (; lo != hi; ++lo) {
            const auto dx = (*lo).x - p.x, dy = (*lo).y - p.y;
            best = std::min(best, dx * dx + dy * dy);
        }
        s.insert(p);
    }
    return best;
}
CLASSIC_MAIN
