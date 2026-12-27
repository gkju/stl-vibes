// Cross-reference: every word in alphabetical order with the lines it appears on. Uses map.
// A textbook exercise, for example in The C Programming Language, exercise 6-3.
#include "classic.hpp"
using Index = std::vector<std::pair<std::string, std::vector<int>>>;

std::vector<std::string> make(classic::Rng& rng, int n) { return classic::text(rng, n); }

Index solve(const std::vector<std::string>& words) {
    dsa::map<std::string, std::vector<int>> index;
    for (int i = 0; i < int(words.size()); ++i) {
        const int line = i / 10;
        auto& lines = index[words[i]];
        if (lines.empty() || lines.back() != line) lines.push_back(line);
    }
    return {index.begin(), index.end()};
}
CLASSIC_MAIN
