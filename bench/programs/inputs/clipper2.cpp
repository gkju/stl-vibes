// Clipper2's complex-polygon benchmark with a fixed seed and without the viewer.
#include "clipper2/clipper.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
using namespace Clipper2Lib;
static Path64 random_poly(int w, int h, unsigned n) { Path64 r; r.reserve(n); for (unsigned i = 0; i < n; ++i) { int x = rand() % w, y = rand() % h; r.push_back(Point64(x, y)); } return r; }
int main(int argc, char** argv) {
    srand(argc > 1 ? std::atoi(argv[1]) : 1); double s = 0; std::size_t pts = 0; double area = 0;
    for (int i = 1000; i <= 7000; i += 1000) {
        Paths64 a{random_poly(800, 600, i)}, b{random_poly(800, 600, i)};
        const auto t = std::chrono::steady_clock::now();
        Paths64 r = BooleanOp(ClipType::Intersection, FillRule::NonZero, a, b);
        s += std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
        for (auto& p : r) pts += p.size(); area += Area(r);
    }
    std::fprintf(stderr, "seconds %.6f\n", s); std::printf("%zu %.3f\n", pts, area);
}
