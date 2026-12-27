// Group words that are anagrams by their sorted letters. Uses unordered_map and sort.
// The method in Programming Pearls, column 2.
#include "classic.hpp"

std::vector<std::string> make(classic::Rng& rng, int n) {
    const auto known = classic::vocabulary(rng, n / 3 + 1);
    std::vector<std::string> words(n);
    for (auto& w : words) {
        w = known[classic::below(rng, known.size())];
        for (std::size_t i = w.size() - 1; i > 0; --i) std::swap(w[i], w[classic::below(rng, i + 1)]);
    }
    return words;
}

// Number of groups of each size.
std::vector<int> solve(const std::vector<std::string>& words) {
    dsa::unordered_map<std::string, std::vector<std::string>> groups;
    for (const auto& w : words) {
        std::string key = w;
        dsa::sort(key.begin(), key.end());
        groups[key].push_back(w);
    }
    std::vector<int> sizes;
    for (const auto& [key, group] : groups) {
        if (sizes.size() <= group.size()) sizes.resize(group.size() + 1);
        ++sizes[group.size()];
    }
    return sizes;
}
CLASSIC_MAIN
