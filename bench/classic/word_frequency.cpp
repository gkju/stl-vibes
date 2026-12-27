// Count words, then list them by falling frequency. Uses unordered_map and sort.
// The problem Jon Bentley set in Programming Pearls (Communications of the ACM, June 1986).
#include "classic.hpp"
using Counts = std::vector<std::pair<std::string, int>>;

std::vector<std::string> make(classic::Rng& rng, int n) { return classic::text(rng, n); }

Counts solve(const std::vector<std::string>& words) {
    dsa::unordered_map<std::string, int> count;
    for (const auto& w : words) ++count[w];
    Counts out(count.begin(), count.end());
    dsa::sort(out.begin(), out.end(), [](const auto& a, const auto& b) {
        return a.second != b.second ? a.second > b.second : a.first < b.first;
    });
    return out;
}
CLASSIC_MAIN
