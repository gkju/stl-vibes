// Conway's Game of Life on an unbounded board that stores only live cells.
// Uses unordered_set and unordered_map. Written from the rules at
// https://en.wikipedia.org/wiki/Conway%27s_Game_of_Life
#include "classic.hpp"
using Cell = std::uint64_t; // x in the high half, y in the low half
using Board = dsa::unordered_set<Cell>;

Cell cell(int x, int y) { return Cell(std::uint32_t(x)) << 32 | std::uint32_t(y); }

struct Soup { std::vector<Cell> cells; int generations; };

// n random cells at about 30% density, then 50 generations.
Soup make(classic::Rng& rng, int n) {
    Soup s{{}, 50};
    const int side = int(std::sqrt(n / 0.3)) + 1;
    for (int i = 0; i < n; ++i) s.cells.push_back(cell(classic::below(rng, side), classic::below(rng, side)));
    return s;
}

Board step(const Board& live) {
    dsa::unordered_map<Cell, int> neighbours;
    for (const Cell c : live) {
        const int x = int(c >> 32), y = int(std::uint32_t(c));
        for (int dx = -1; dx <= 1; ++dx)
            for (int dy = -1; dy <= 1; ++dy)
                if (dx || dy) ++neighbours[cell(x + dx, y + dy)];
    }
    Board next;
    for (const auto& [c, n] : neighbours)
        if (n == 3 || (n == 2 && live.count(c))) next.insert(c);
    return next;
}

// Live cells after every generation.
std::vector<int> solve(const Soup& in) {
    Board live(in.cells.begin(), in.cells.end());
    std::vector<int> population;
    for (int g = 0; g < in.generations; ++g) {
        live = step(live);
        population.push_back(int(live.size()));
    }
    return population;
}
CLASSIC_MAIN
