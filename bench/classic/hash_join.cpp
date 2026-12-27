// Classic hash join: build a table from the smaller relation, probe it with the larger one.
// Half the probes find a match. Uses unordered_map.
// Written from the description at https://en.wikipedia.org/wiki/Hash_join
#include "classic.hpp"
struct Relations { std::vector<std::pair<int, int>> items, orders; }; // (item, price), (item, quantity)

Relations make(classic::Rng& rng, int n) {
    Relations r;
    std::vector<int> ids(2 * n);
    for (int i = 0, id = 0; i < 2 * n; ++i) ids[i] = id += 1 + classic::below(rng, 200);
    for (int i = 2 * n - 1; i > 0; --i) std::swap(ids[i], ids[classic::below(rng, i + 1)]);
    for (int i = 0; i < n; ++i) r.items.push_back({ids[i], 1 + classic::below(rng, 1000)});
    for (int i = 0; i < 8 * n; ++i) r.orders.push_back({ids[classic::below(rng, 2 * n)], 1 + classic::below(rng, 10)});
    return r;
}

// Joined rows and total value.
std::pair<int, std::int64_t> solve(const Relations& r) {
    dsa::unordered_map<int, int> price;
    price.reserve(r.items.size());
    for (const auto& [item, p] : r.items) price.emplace(item, p);
    int rows = 0;
    std::int64_t total = 0;
    for (const auto& [item, quantity] : r.orders) {
        const auto it = price.find(item);
        if (it == price.end()) continue;
        ++rows;
        total += std::int64_t((*it).second) * quantity;
    }
    return {rows, total};
}
CLASSIC_MAIN
