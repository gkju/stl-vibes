// Suffix array by prefix doubling, sorting by a pair of ranks in every round. Uses sort.
// Written from the prefix doubling description at https://en.wikipedia.org/wiki/Suffix_array
#include "classic.hpp"

std::string make(classic::Rng& rng, int n) {
    std::string s;
    for (const auto& w : classic::text(rng, n / 7 + 1)) s += w + ' ';
    return s;
}

std::vector<int> solve(const std::string& s) {
    const int n = int(s.size());
    std::vector<int> order(n), rank(s.begin(), s.end()), next(n);
    std::iota(order.begin(), order.end(), 0);
    for (int k = 1; ; k *= 2) {
        const auto before = [&](int a, int b) {
            if (rank[a] != rank[b]) return rank[a] < rank[b];
            return (a + k < n ? rank[a + k] : -1) < (b + k < n ? rank[b + k] : -1);
        };
        dsa::sort(order.begin(), order.end(), before);
        next[order[0]] = 0;
        for (int i = 1; i < n; ++i) next[order[i]] = next[order[i - 1]] + before(order[i - 1], order[i]);
        rank.swap(next);
        if (rank[order[n - 1]] == n - 1) return order;
    }
}
CLASSIC_MAIN
