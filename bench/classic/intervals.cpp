// Union of intervals under insertion and removal. Uses set.
// From KACTL content/various/IntervalContainer.h (CC0). The original shortens an interval by
// writing through a const reference into the set. This erases and inserts instead.
#include "classic.hpp"
using Interval = std::pair<int, int>;
using Intervals = dsa::set<Interval>;
struct Change { bool add; int l, r; };

std::vector<Change> make(classic::Rng& rng, int n) {
    std::vector<Change> v(n);
    for (auto& c : v) {
        const int l = classic::below(rng, 20 * classic::u64(n));
        c = {rng() % 3 != 0, l, l + 1 + classic::below(rng, 30)};
    }
    return v;
}

Intervals::iterator add(Intervals& is, int l, int r) {
    auto it = is.lower_bound({l, r}), before = it;
    while (it != is.end() && (*it).first <= r) {
        r = std::max(r, (*it).second);
        before = it = is.erase(it);
    }
    if (it != is.begin() && (*--it).second >= l) {
        l = std::min(l, (*it).first);
        r = std::max(r, (*it).second);
        is.erase(it);
    }
    return is.insert(before, {l, r});
}

void remove(Intervals& is, int l, int r) {
    const auto it = add(is, l, r);
    const auto [l2, r2] = *it;
    is.erase(it);
    if (l2 != l) is.emplace(l2, l);
    if (r2 != r) is.emplace(r, r2);
}

std::vector<Interval> solve(const std::vector<Change>& changes) {
    Intervals is;
    for (const auto& c : changes) {
        if (c.add) add(is, c.l, c.r);
        else remove(is, c.l, c.r);
    }
    return {is.begin(), is.end()};
}
CLASSIC_MAIN
