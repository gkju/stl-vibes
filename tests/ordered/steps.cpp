// Searches for keys that only a comparator orders, at every small size and in larger trees.
#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include "keys.hpp"

#include <algorithm>
#include <cstdint>
#include <numeric>
#include <random>
#include <set>
#include <utility>
#include <vector>

namespace {

namespace bminus = vibes::detail::bminus;

constexpr int most = 40000;
// Rank of each index, all different.
const std::vector<int>& table() {
    static const std::vector<int> ranks = [] {
        std::vector<int> r(2 * most);
        std::iota(r.begin(), r.end(), 0);
        std::shuffle(r.begin(), r.end(), std::mt19937_64(5));
        return r;
    }();
    return ranks;
}

struct by_table {
    const int* ranks = table().data();
    bool operator()(int a, int b) const { return ranks[a] < ranks[b]; }
};
struct handle {
    const int* at;
};
struct by_target {
    bool operator()(handle a, handle b) const { return *a.at < *b.at; }
};
struct two {
    int a, b;
};
struct by_both {
    bool operator()(const two& x, const two& y) const { return x.a != y.a ? x.a < y.a : x.b < y.b; }
};

static_assert(bminus::reads_elsewhere<int, by_table> && bminus::reads_elsewhere<handle, by_target>);
static_assert(!bminus::reads_elsewhere<int, std::less<int>> && !bminus::reads_elsewhere<two, by_both>);
static_assert(!bminus::reads_elsewhere<std::pair<int, int>, std::less<std::pair<int, int>>>);

template<class K> K make(int i);
template<> int make<int>(int i) { return i; }
template<> handle make<handle>(int i) { return {table().data() + i}; }
template<> two make<two>(int i) { return {table()[static_cast<std::size_t>(i)] / 16, table()[static_cast<std::size_t>(i)] % 16}; }
template<> std::pair<int, int> make<std::pair<int, int>>(int i) { return {make<two>(i).a, make<two>(i).b}; }

// Compares every search for key i with the sorted ranks of the keys that are there.
template<class S>
void search(const S& s, const std::vector<int>& sorted, int i) {
    const auto k = make<typename S::key_type>(i);
    const int r = table()[static_cast<std::size_t>(i)];
    const auto lo = std::lower_bound(sorted.begin(), sorted.end(), r), hi = std::upper_bound(lo, sorted.end(), r);
    const auto first = s.lower_bound(k), last = s.upper_bound(k);
    const auto is = [&](auto it, auto at) {
        if (at == sorted.end()) return it == s.end();
        const auto same = [&](const auto& found) { return !s.key_comp()(k, found) == (*at <= r) && !s.key_comp()(found, k) == (*at >= r); };
        return it != s.end() && same(*it);
    };
    CHECK(is(first, lo) && is(last, hi));
    CHECK(std::distance(first, last) == hi - lo);
    CHECK(s.contains(k) == (lo != hi) && s.count(k) == static_cast<std::size_t>(hi - lo));
    CHECK((s.find(k) != s.end()) == (lo != hi));
}

template<class S>
void grow() {
    constexpr bool multi = !requires(S& s, const typename S::key_type& k) { s.insert(k).second; };
    std::mt19937_64 rng(9);
    S s;
    std::vector<int> sorted;
    for (int n = 0; n <= 200; ++n) {
        for (int i = 0; i < 400; ++i) search(s, sorted, i);
        const int i = static_cast<int>(rng() % 400);
        const int r = table()[static_cast<std::size_t>(i)];
        const auto at = std::upper_bound(sorted.begin(), sorted.end(), r);
        if (multi || at == sorted.begin() || at[-1] != r) sorted.insert(at, r);
        s.insert(make<typename S::key_type>(i));
        CHECK(s.size() == sorted.size());
    }
    // Large sets are searched differently once the comparator reads much memory.
    for (int i = 0; i < most; ++i) s.insert(make<typename S::key_type>(2 * i));
    sorted.clear();
    for (const auto& k : s) {
        if constexpr (std::is_same_v<typename S::key_type, int>) sorted.push_back(table()[static_cast<std::size_t>(k)]);
        else if constexpr (std::is_same_v<typename S::key_type, handle>) sorted.push_back(*k.at);
        else if constexpr (std::is_same_v<typename S::key_type, two>) sorted.push_back(k.a * 16 + k.b);
        else sorted.push_back(k.first * 16 + k.second);
    }
    CHECK(sorted.size() == s.size() && std::is_sorted(sorted.begin(), sorted.end()));
    while (s.size() > 15000) {
        for (int i = 0; i < 2000; ++i) search(s, sorted, static_cast<int>(rng() % (2 * most)));
        s.erase(s.begin(), std::next(s.begin(), 6000));
        sorted.erase(sorted.begin(), sorted.begin() + 6000);
    }
}

} // namespace

int main() {
#if VIBES_TEST_PART == 0
    grow<vibes::set<int, by_table>>();
    grow<vibes::multiset<int, by_table>>();
#elif VIBES_TEST_PART == 1
    grow<vibes::set<handle, by_target>>();
    grow<vibes::multiset<handle, by_target>>();
#elif VIBES_TEST_PART == 2
    grow<vibes::set<two, by_both>>();
    grow<vibes::multiset<two, by_both>>();
#else
    grow<vibes::set<std::pair<int, int>>>();
    grow<vibes::multiset<std::pair<int, int>>>();
#endif
}
