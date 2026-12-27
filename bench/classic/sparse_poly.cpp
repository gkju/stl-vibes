// Product of two sparse polynomials with n terms each, as a map from exponent to coefficient.
// The usual textbook representation. Uses map.
#include "classic.hpp"
using Poly = dsa::map<int, std::int64_t>;
using Terms = std::vector<std::pair<int, std::int64_t>>;

std::pair<Terms, Terms> make(classic::Rng& rng, int n) {
    std::pair<Terms, Terms> in;
    for (auto* p : {&in.first, &in.second})
        for (int k = 0, e = 0; k < n; ++k) p->push_back({e += 1 + classic::below(rng, 100), classic::below(rng, 199) - 99});
    return in;
}

Terms solve(const std::pair<Terms, Terms>& in) {
    const Poly a(in.first.begin(), in.first.end()), b(in.second.begin(), in.second.end());
    Poly product;
    for (const auto& [ea, ca] : a)
        for (const auto& [eb, cb] : b) product[ea + eb] += ca * cb;
    Terms out;
    for (const auto& [e, c] : product)
        if (c != 0) out.push_back({e, c});
    return out;
}
CLASSIC_MAIN
