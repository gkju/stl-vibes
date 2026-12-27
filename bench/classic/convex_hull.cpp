// Convex hull by monotone chain. Uses sort.
// From KACTL content/geometry/ConvexHull.h (Unlicense).
#include "classic.hpp"
struct Point {
    std::int64_t x, y;
    bool operator<(const Point& p) const { return x != p.x ? x < p.x : y < p.y; }
    bool operator==(const Point&) const = default;
};
std::int64_t cross(const Point& o, const Point& a, const Point& b) {
    return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x);
}
void digest(classic::u64& h, const Point& p) { classic::digest(h, p.x); classic::digest(h, p.y); }

std::vector<Point> make(classic::Rng& rng, int n) {
    std::vector<Point> v(n);
    for (auto& p : v) p = {classic::below(rng, 1000000000), classic::below(rng, 1000000000)};
    return v;
}

// Counter-clockwise from the smallest point.
std::vector<Point> solve(std::vector<Point> pts) {
    if (pts.size() <= 1) return pts;
    dsa::sort(pts.begin(), pts.end());
    std::vector<Point> h(pts.size() + 1);
    int s = 0, t = 0;
    for (int it = 2; it--; s = --t, std::reverse(pts.begin(), pts.end()))
        for (const Point& p : pts) {
            while (t >= s + 2 && cross(h[t - 2], h[t - 1], p) <= 0) t--;
            h[t++] = p;
        }
    return {h.begin(), h.begin() + t - (t == 2 && h[0] == h[1])};
}
CLASSIC_MAIN
