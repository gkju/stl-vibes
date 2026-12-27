// Breadth-first search through all 9!/2 positions of the 8-puzzle. Uses unordered_set.
// The standard state-space search exercise. The size argument is ignored.
#include "classic.hpp"

std::string make(classic::Rng& rng, int) {
    std::string s = "123456780";
    for (int i = 8; i > 0; --i) std::swap(s[i], s[classic::below(rng, i + 1)]);
    return s;
}

// Number of positions first reached after each number of moves.
std::vector<int> solve(const std::string& start) {
    dsa::unordered_set<std::string> seen{start};
    std::vector<int> levels;
    std::vector<std::string> level{start}, next;
    while (!level.empty()) {
        levels.push_back(int(level.size()));
        next.clear();
        for (auto& s : level) {
            const int at = int(s.find('0')), row = at / 3, col = at % 3;
            const auto visit = [&](int to) {
                std::swap(s[at], s[to]);
                if (seen.insert(s).second) next.push_back(s);
                std::swap(s[at], s[to]);
            };
            if (row > 0) visit(at - 3);
            if (row < 2) visit(at + 3);
            if (col > 0) visit(at - 1);
            if (col < 2) visit(at + 1);
        }
        level.swap(next);
    }
    return levels;
}
CLASSIC_MAIN
