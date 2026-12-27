// Count inversions by coordinate compression and a Fenwick tree. Uses sort.
// The tree is from KACTL content/data-structures/FenwickTree.h (CC0).
#include "classic.hpp"
struct Fenwick {
    std::vector<std::int64_t> s;
    explicit Fenwick(int n) : s(n) {}
    void update(int pos, std::int64_t dif) { for (; pos < int(s.size()); pos |= pos + 1) s[pos] += dif; }
    std::int64_t query(int pos) { // Sum of values in [0, pos).
        std::int64_t res = 0;
        for (; pos > 0; pos &= pos - 1) res += s[pos - 1];
        return res;
    }
};

std::vector<int> make(classic::Rng& rng, int n) {
    std::vector<int> v(n);
    for (auto& x : v) x = int(rng());
    return v;
}

std::int64_t solve(const std::vector<int>& v) {
    auto keys = v;
    dsa::sort(keys.begin(), keys.end());
    keys.erase(std::unique(keys.begin(), keys.end()), keys.end());
    Fenwick seen(int(keys.size()));
    std::int64_t total = 0;
    for (int i = 0; i < int(v.size()); ++i) {
        const int rank = int(std::lower_bound(keys.begin(), keys.end(), v[i]) - keys.begin());
        total += i - seen.query(rank + 1);
        seen.update(rank, 1);
    }
    return total;
}
CLASSIC_MAIN
