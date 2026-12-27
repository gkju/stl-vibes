// Two-sample Kolmogorov-Smirnov statistic: the largest gap between two empirical distributions.
// Uses sort. Written from https://en.wikipedia.org/wiki/Kolmogorov%E2%80%93Smirnov_test
#include "classic.hpp"
using Samples = std::pair<std::vector<double>, std::vector<double>>;

Samples make(classic::Rng& rng, int n) {
    Samples s{std::vector<double>(n), std::vector<double>(n)};
    for (auto& x : s.first) x = classic::unit(rng);
    for (auto& x : s.second) x = std::pow(classic::unit(rng), 1.1);
    return s;
}

// The gap times the product of the sample sizes, which is a whole number.
std::int64_t solve(Samples in) {
    auto& [a, b] = in;
    dsa::sort(a.begin(), a.end());
    dsa::sort(b.begin(), b.end());
    std::size_t i = 0, j = 0;
    std::int64_t gap = 0;
    while (i < a.size() && j < b.size()) {
        const double x = std::min(a[i], b[j]);
        while (i < a.size() && a[i] == x) ++i;
        while (j < b.size() && b[j] == x) ++j;
        gap = std::max(gap, std::abs(std::int64_t(i * b.size()) - std::int64_t(j * a.size())));
    }
    return gap;
}
CLASSIC_MAIN
