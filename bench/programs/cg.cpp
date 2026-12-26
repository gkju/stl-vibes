// Conjugate gradient on a 2-D Poisson problem in double, written with inner_product and transform.
// Prints 9 digits: Clang fuses the multiply-add in std::inner_product but not in the vibes one.
#include "swap.hpp"
#include <cmath>
int main() {
    const int w = 512, n = w * w;
    alg::vector<double> x(n), b(n, 1.0), r = b, p = b, q(n);
    double rr = alg::inner_product(r.begin(), r.end(), r.begin(), 0.0);
    int it = 0;
    for (; it < 300 && rr > 1e-10; ++it) {
        for (int i = 0; i < w; ++i) for (int j = 0; j < w; ++j) {
            const int k = i * w + j;
            q[k] = 4 * p[k] - (i ? p[k - w] : 0) - (i + 1 < w ? p[k + w] : 0) - (j ? p[k - 1] : 0) - (j + 1 < w ? p[k + 1] : 0);
        }
        const double a = rr / alg::inner_product(p.begin(), p.end(), q.begin(), 0.0);
        alg::transform(x.begin(), x.end(), p.begin(), x.begin(), [a](double u, double v) { return u + a * v; });
        alg::transform(r.begin(), r.end(), q.begin(), r.begin(), [a](double u, double v) { return u - a * v; });
        const double next = alg::inner_product(r.begin(), r.end(), r.begin(), 0.0), beta = next / rr;
        alg::transform(r.begin(), r.end(), p.begin(), p.begin(), [beta](double u, double v) { return u + beta * v; });
        rr = next;
    }
    std::printf("%d %.9g %.9g\n", it, rr, x[n / 2 + w / 2]);
}
