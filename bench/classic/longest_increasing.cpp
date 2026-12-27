// Length of the longest strictly increasing subsequence. Uses set.
// From TheAlgorithms/C-Plus-Plus dynamic_programming/longest_increasing_subsequence_nlogn.cpp (MIT).
#include "classic.hpp"

std::vector<int> make(classic::Rng& rng, int n) {
    std::vector<int> v(n);
    for (auto& x : v) x = classic::below(rng, INT_MAX);
    return v;
}

int solve(const std::vector<int>& arr) {
    dsa::set<int> active;
    for (int x : arr) {
        const auto it = active.lower_bound(x);
        if (it == active.end()) active.insert(x);
        else if (*it > x) {
            active.erase(it);
            active.insert(x);
        }
    }
    return int(active.size());
}
CLASSIC_MAIN
