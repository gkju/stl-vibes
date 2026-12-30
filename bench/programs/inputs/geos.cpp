// Runs the same GEOS operations as its benchmarks and prints a hash of each result, to compare builds.
#include <geos_c.h>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <vector>
#include <random>
static GEOSContextHandle_t h;
static void show(const char* n, GEOSGeometry* g) {
    if (!g) { std::printf("%s null\n", n); return; }
    std::size_t k; unsigned char* b = GEOSGeomToWKB_buf_r(h, g, &k); std::uint64_t x = 14695981039346656037u;
    for (std::size_t i = 0; i < k; ++i) x = (x ^ b[i]) * 1099511628211u;
    double a; GEOSArea_r(h, g, &a); std::printf("%s %zu %llx area %.6f\n", n, k, (unsigned long long)x, a); GEOSFree_r(h, b); GEOSGeom_destroy_r(h, g);
}
static GEOSGeometry* box(double x, double y, double w) {
    auto* s = GEOSCoordSeq_create_r(h, 5, 2); const double px[] = {x, x + w, x + w, x, x}, py[] = {y, y, y + w, y + w, y};
    for (unsigned i = 0; i < 5; ++i) GEOSCoordSeq_setXY_r(h, s, i, px[i], py[i]);
    return GEOSGeom_createPolygon_r(h, GEOSGeom_createLinearRing_r(h, s), nullptr, 0);
}
int main() {
    h = GEOS_init_r(); std::mt19937 r(1); std::uniform_real_distribution<double> u(0, 100);
    std::vector<GEOSGeometry*> g;
    for (int i = 0; i < 150; ++i) for (int j = 0; j < 150; ++j) g.push_back(box(i, j, 1));
    auto* c = GEOSGeom_createCollection_r(h, GEOS_GEOMETRYCOLLECTION, g.data(), g.size()); show("coverage", GEOSCoverageUnion_r(h, c)); GEOSGeom_destroy_r(h, c); g.clear();
    for (int i = 0; i < 20000; ++i) { double x = u(r), y = u(r); g.push_back(GEOSGeom_createPointFromXY_r(h, x, y)); }
    c = GEOSGeom_createCollection_r(h, GEOS_MULTIPOINT, g.data(), g.size()); show("voronoi", GEOSVoronoiDiagram_r(h, c, nullptr, 0, 0)); show("delaunay", GEOSDelaunayTriangulation_r(h, c, 0, 0)); GEOSGeom_destroy_r(h, c); g.clear();
    for (int i = 0; i < 3000; ++i) { double x = u(r), y = u(r); g.push_back(box(x, y, 1.5)); }
    c = GEOSGeom_createCollection_r(h, GEOS_GEOMETRYCOLLECTION, g.data(), g.size()); auto* q = GEOSUnaryUnion_r(h, c); show("buffer", GEOSBuffer_r(h, q, .3, 8)); show("erode", GEOSBuffer_r(h, q, -.2, 8)); show("union", q); GEOSGeom_destroy_r(h, c);
    GEOS_finish_r(h);
}
