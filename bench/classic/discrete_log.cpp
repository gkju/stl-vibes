// Discrete logarithm by baby steps and giant steps, about sqrt(n) of each. Uses unordered_map.
// From KACTL content/number-theory/ModLog.h (CC0).
#include "classic.hpp"
struct Problem { std::int64_t a, b, m; };

Problem make(classic::Rng& rng, int n) {
    const std::int64_t m = n / 2 + classic::below(rng, n / 2) + 2, a = 1 + classic::below(rng, m - 1);
    std::int64_t b = 1 % m;
    for (int k = classic::below(rng, 1000000); k; --k) b = b * a % m;
    return {a, b, m};
}

// Smallest x > 0 with a^x = b (mod m), or -1.
std::int64_t solve(const Problem& in) {
    const auto [a, b, m] = in;
    std::int64_t n = std::int64_t(std::sqrt(double(m))) + 1, e = 1, f = 1, j = 1;
    dsa::unordered_map<std::int64_t, std::int64_t> steps;
    while (j <= n && (e = f = e * a % m) != b % m) steps[e * b % m] = j++;
    if (e == b % m) return j;
    if (std::gcd(m, e) == std::gcd(m, b))
        for (int i = 2; i < n + 2; ++i)
            if (steps.count(e = e * f % m)) return n * i - steps[e];
    return -1;
}
CLASSIC_MAIN
