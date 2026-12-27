// Median of a sliding window, with an iterator that follows it. Uses set.
// From TheAlgorithms/C-Plus-Plus probability/windowed_median.cpp (MIT). The original keeps a
// multiset. This keeps a set of (value, position), which also makes every key distinct.
#include "classic.hpp"
struct Series { std::vector<int> values; int window; };

Series make(classic::Rng& rng, int n) {
    Series s{std::vector<int>(n), std::min(1001, n / 8 | 1)};
    for (auto& x : s.values) x = classic::below(rng, 1000000);
    return s;
}

std::vector<int> solve(const Series& in) {
    dsa::set<std::pair<int, int>> sorted;
    auto median = sorted.begin();
    std::vector<int> out;
    for (int i = 0; i < int(in.values.size()); ++i) {
        const std::pair<int, int> next{in.values[i], i};
        sorted.insert(next);
        if (sorted.size() == 1) median = sorted.begin();
        else if (next < *median && sorted.size() % 2 == 0) --median;
        else if (*median < next && sorted.size() % 2 != 0) ++median;
        if (i >= in.window) {
            const std::pair<int, int> old{in.values[i - in.window], i - in.window};
            if (old <= *median && sorted.size() % 2 == 0) ++median;
            else if (old >= *median && sorted.size() % 2 != 0) --median;
            sorted.erase(old);
        }
        if (i >= in.window - 1) out.push_back((*median).first);
    }
    return out;
}
CLASSIC_MAIN
