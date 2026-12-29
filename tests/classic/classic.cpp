// Checks every program in bench/classic against brute force on small inputs or published answers.
#define CLASSIC_TEST
#include "../../bench/classic/classic.hpp"
#include "../../bench/classic/union_find.hpp"
#include "check.hpp"
#include <climits>
#include <numeric>
#define PROGRAM(name) namespace name {
PROGRAM(closest_pair)
#include "../../bench/classic/closest_pair.cpp"
} PROGRAM(intervals)
#include "../../bench/classic/intervals.cpp"
} PROGRAM(longest_increasing)
#include "../../bench/classic/longest_increasing.cpp"
} PROGRAM(dijkstra)
#include "../../bench/classic/dijkstra.cpp"
} PROGRAM(dijkstra_queue)
#include "../../bench/classic/dijkstra_queue.cpp"
} PROGRAM(window_median)
#include "../../bench/classic/window_median.cpp"
} PROGRAM(manhattan_mst)
#include "../../bench/classic/manhattan_mst.cpp"
} PROGRAM(word_index)
#include "../../bench/classic/word_index.cpp"
} PROGRAM(sparse_poly)
#include "../../bench/classic/sparse_poly.cpp"
} PROGRAM(word_frequency)
#include "../../bench/classic/word_frequency.cpp"
} PROGRAM(discrete_log)
#include "../../bench/classic/discrete_log.cpp"
} PROGRAM(lru_cache)
#include "../../bench/classic/lru_cache.cpp"
} PROGRAM(lzw)
#include "../../bench/classic/lzw.cpp"
} PROGRAM(hash_join)
#include "../../bench/classic/hash_join.cpp"
} PROGRAM(k_nucleotide)
#include "../../bench/classic/k_nucleotide.cpp"
} PROGRAM(eight_puzzle)
#include "../../bench/classic/eight_puzzle.cpp"
} PROGRAM(life)
#include "../../bench/classic/life.cpp"
} PROGRAM(spelling)
#include "../../bench/classic/spelling.cpp"
} PROGRAM(convex_hull)
#include "../../bench/classic/convex_hull.cpp"
} PROGRAM(kruskal)
#include "../../bench/classic/kruskal.cpp"
} PROGRAM(inversions)
#include "../../bench/classic/inversions.cpp"
} PROGRAM(suffix_array)
#include "../../bench/classic/suffix_array.cpp"
} PROGRAM(anagrams)
#include "../../bench/classic/anagrams.cpp"
} PROGRAM(kolmogorov_smirnov)
#include "../../bench/classic/kolmogorov_smirnov.cpp"
}

using std::vector;
using i64 = std::int64_t;

// Dense Prim, to check both spanning tree programs. cost < 0 means no edge.
template<class Cost>
i64 spanning_forest(int n, Cost cost) {
    vector<i64> best(n, LLONG_MAX);
    vector<char> done(n);
    i64 total = 0;
    for (int step = 0; step < n; ++step) {
        int at = -1;
        for (int i = 0; i < n; ++i) if (!done[i] && (at < 0 || best[i] < best[at])) at = i;
        done[at] = 1;
        if (best[at] != LLONG_MAX) total += best[at];
        for (int i = 0; i < n; ++i) if (const i64 c = cost(at, i); !done[i] && c >= 0) best[i] = std::min(best[i], c);
    }
    return total;
}

int main() {
    classic::Rng rng(7);
    for (int round = 0; round < 200; ++round) {
        const int n = 2 + classic::below(rng, 60);
        {
            auto v = closest_pair::make(rng, n);
            if (round % 2) for (auto& p : v) p.x %= 30, p.y %= 30;
            i64 best = LLONG_MAX;
            for (int i = 0; i < n; ++i)
                for (int j = 0; j < i; ++j) best = std::min(best, (v[i].x - v[j].x) * (v[i].x - v[j].x) + (v[i].y - v[j].y) * (v[i].y - v[j].y));
            CHECK(closest_pair::solve(v) == best);
        }
        {
            const auto in = intervals::make(rng, n);
            vector<char> covered(20 * n + 40);
            for (const auto& c : in) std::fill(covered.begin() + c.l, covered.begin() + c.r, c.add);
            vector<std::pair<int, int>> want;
            for (int i = 0; i < int(covered.size()); ++i)
                if (covered[i]) {
                    if (i && covered[i - 1]) want.back().second = i + 1;
                    else want.push_back({i, i + 1});
                }
            CHECK(intervals::solve(in) == want);
        }
        {
            auto v = longest_increasing::make(rng, n);
            if (round % 2) for (auto& x : v) x %= 20;
            vector<int> length(n, 1);
            for (int i = 0; i < n; ++i) for (int j = 0; j < i; ++j) if (v[j] < v[i]) length[i] = std::max(length[i], length[j] + 1);
            CHECK(longest_increasing::solve(v) == *std::max_element(length.begin(), length.end()));
        }
        {
            const auto g = dijkstra::make(rng, n);
            vector<int> dist(n, INT_MAX);
            dist[0] = 0;
            for (int k = 0; k < n; ++k)
                for (int v = 0; v < n; ++v)
                    if (dist[v] != INT_MAX) for (const auto& [to, w] : g[v]) dist[to] = std::min(dist[to], dist[v] + w);
            CHECK(dijkstra::solve(g) == dist);
            CHECK(dijkstra_queue::solve(g) == dist);
        }
        {
            auto in = window_median::make(rng, 8 * n);
            if (round % 2) for (auto& x : in.values) x %= 5;
            vector<int> want;
            for (int i = in.window; i <= 8 * n; ++i) {
                vector<int> w(in.values.begin() + i - in.window, in.values.begin() + i);
                std::sort(w.begin(), w.end());
                want.push_back(w[in.window / 2]);
            }
            CHECK(window_median::solve(in) == want);
        }
        {
            auto v = manhattan_mst::make(rng, n);
            if (round % 2) for (auto& p : v) p.x %= 20, p.y %= 20;
            CHECK(manhattan_mst::solve(v) == spanning_forest(n, [&](int a, int b) { return i64(std::abs(v[a].x - v[b].x) + std::abs(v[a].y - v[b].y)); }));
        }
        {
            const auto g = kruskal::make(rng, n);
            vector<i64> cost(n * n, -1);
            for (const auto& e : g.edges)
                for (int at : {e.a * n + e.b, e.b * n + e.a}) if (cost[at] < 0 || e.weight < cost[at]) cost[at] = e.weight;
            CHECK(kruskal::solve(g) == spanning_forest(n, [&](int a, int b) { return cost[a * n + b]; }));
        }
        {
            const auto words = word_index::make(rng, 10 * n);
            auto sorted = words;
            std::sort(sorted.begin(), sorted.end());
            sorted.erase(std::unique(sorted.begin(), sorted.end()), sorted.end());
            word_index::Index index;
            word_frequency::Counts counts;
            for (const auto& w : sorted) {
                index.push_back({w, {}});
                for (int line = 0; line < n; ++line)
                    if (std::find(words.begin() + 10 * line, words.begin() + 10 * line + 10, w) != words.begin() + 10 * line + 10) index.back().second.push_back(line);
                counts.push_back({w, int(std::count(words.begin(), words.end(), w))});
            }
            CHECK(word_index::solve(words) == index);
            std::stable_sort(counts.begin(), counts.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
            CHECK(word_frequency::solve(words) == counts);
        }
        {
            const auto in = sparse_poly::make(rng, n);
            vector<i64> dense(200 * n + 1);
            for (const auto& [ea, ca] : in.first) for (const auto& [eb, cb] : in.second) dense[ea + eb] += ca * cb;
            sparse_poly::Terms want;
            for (int e = 0; e < int(dense.size()); ++e) if (dense[e]) want.push_back({e, dense[e]});
            CHECK(sparse_poly::solve(in) == want);
        }
        {
            const auto in = discrete_log::make(rng, 20 * n);
            i64 want = -1, power = 1;
            for (int x = 1; x <= 20 * n && want < 0; ++x) if ((power = power * in.a % in.m) == in.b) want = x;
            CHECK(want > 0 && discrete_log::solve(in) == want);
        }
        {
            const auto in = lru_cache::make(rng, 20 * n);
            vector<std::uint64_t> recent;
            int hits = 0;
            for (auto page : in.pages) {
                const auto it = std::find(recent.begin(), recent.end(), page);
                if (it != recent.end()) ++hits, recent.erase(it);
                else if (recent.size() == in.capacity) recent.pop_back();
                recent.insert(recent.begin(), page);
            }
            CHECK(lru_cache::solve(in) == hits);
        }
        {
            const auto s = lzw::make(rng, 50 * n);
            const auto codes = lzw::solve(s);
            CHECK(codes.size() < s.size());
            vector<std::string> known(256); // Decompress and compare.
            for (int i = 0; i < 256; ++i) known[i] = char(i);
            std::string out = known[codes[0]], last = out;
            for (std::size_t i = 1; i < codes.size(); ++i) {
                const std::string entry = codes[i] < int(known.size()) ? known[codes[i]] : last + last[0];
                known.push_back(last + entry[0]);
                out += last = entry;
            }
            CHECK(out == s);
        }
        {
            const auto r = hash_join::make(rng, n);
            std::pair<int, i64> want{};
            for (const auto& [a, quantity] : r.orders) for (const auto& [b, price] : r.items) if (a == b) ++want.first, want.second += i64(price) * quantity;
            CHECK(want.first > 0 && hash_join::solve(r) == want);
        }
        {
            auto v = convex_hull::make(rng, n);
            if (round % 2) for (auto& p : v) p.x %= 8, p.y %= 8;
            // A hull vertex is a point that is not inside or on a triangle or segment of others.
            const auto hull = convex_hull::solve(v);
            const int h = int(hull.size());
            for (int i = 0; i < h && h > 2; ++i) {
                CHECK(convex_hull::cross(hull[i], hull[(i + 1) % h], hull[(i + 2) % h]) > 0);
                for (const auto& p : v) CHECK(convex_hull::cross(hull[i], hull[(i + 1) % h], p) >= 0);
            }
            for (const auto& p : hull) CHECK(std::find(v.begin(), v.end(), p) != v.end());
        }
        {
            auto v = inversions::make(rng, n);
            if (round % 2) for (auto& x : v) x %= 10;
            i64 want = 0;
            for (int i = 0; i < n; ++i) for (int j = 0; j < i; ++j) want += v[j] > v[i];
            CHECK(inversions::solve(v) == want);
        }
        {
            const auto s = round % 2 ? std::string(n, 'a') : suffix_array::make(rng, 5 * n);
            const auto order = suffix_array::solve(s);
            CHECK(order.size() == s.size());
            for (std::size_t i = 1; i < order.size(); ++i) CHECK(s.compare(order[i - 1], s.npos, s, order[i]) < 0);
        }
        {
            const auto words = anagrams::make(rng, 5 * n);
            vector<int> want;
            for (std::size_t i = 0; i < words.size(); ++i) {
                std::size_t size = 0, first = words.size();
                for (std::size_t j = 0; j < words.size(); ++j)
                    if (std::is_permutation(words[i].begin(), words[i].end(), words[j].begin(), words[j].end())) ++size, first = std::min(first, j);
                if (first != i) continue;
                if (want.size() <= size) want.resize(size + 1);
                ++want[size];
            }
            CHECK(anagrams::solve(words) == want);
        }
        {
            auto s = kolmogorov_smirnov::make(rng, n);
            if (round % 2) for (auto* v : {&s.first, &s.second}) for (auto& x : *v) x = std::floor(8 * x);
            i64 want = 0;
            for (const auto* v : {&s.first, &s.second})
                for (double x : *v) {
                    const auto below = [x](double y) { return y <= x; };
                    want = std::max(want, std::abs(i64(n) * std::count_if(s.first.begin(), s.first.end(), below) - i64(n) * std::count_if(s.second.begin(), s.second.end(), below)));
                }
            CHECK(kolmogorov_smirnov::solve(s) == want);
        }
        {
            life::Soup soup = life::make(rng, n);
            soup.generations = 10;
            vector<char> live(100 * 100);
            for (auto c : soup.cells) live[(int(c >> 32) + 40) * 100 + int(c & 0xffffffff) + 40] = 1;
            const auto got = life::solve(soup);
            for (int g = 0; g < 10; ++g) {
                auto next = live;
                for (int x = 1; x < 99; ++x)
                    for (int y = 1; y < 99; ++y) {
                        int around = -live[x * 100 + y];
                        for (int dx = -1; dx <= 1; ++dx) for (int dy = -1; dy <= 1; ++dy) around += live[(x + dx) * 100 + y + dy];
                        next[x * 100 + y] = around == 3 || (around == 2 && live[x * 100 + y]);
                    }
                live = next;
                CHECK(got[g] == std::count(live.begin(), live.end(), 1));
            }
        }
    }
    // The R-pentomino settles at 116 cells in generation 1103.
    life::Soup pentomino{{}, 1200};
    for (auto [x, y] : {std::pair{1, 0}, {2, 0}, {0, 1}, {1, 1}, {1, 2}}) pentomino.cells.push_back(life::cell(x, y));
    const auto population = life::solve(pentomino);
    CHECK(population[1102] == 116 && population.back() == 116);
    // All 9!/2 positions of the 8-puzzle.
    const auto levels = eight_puzzle::solve("123456780");
    CHECK(std::accumulate(levels.begin(), levels.end(), 0) == 181440);
    // The Benchmarks Game publishes this output for N = 1000.
    CHECK(k_nucleotide::solve(k_nucleotide::make(rng, 1000)) ==
          "T 31.520\nA 29.600\nC 19.480\nG 19.400\n\n"
          "AT 9.922\nTT 9.602\nTA 9.402\nAA 8.402\nGA 6.321\nTC 6.301\nTG 6.201\nGT 6.041\nCT 5.961\nAG 5.841\n"
          "CA 5.461\nAC 5.441\nCC 4.041\nCG 4.021\nGC 3.701\nGG 3.341\n\n"
          "54\tGGT\n24\tGGTA\n4\tGGTATT\n0\tGGTATTTTAATT\n0\tGGTATTTTAATTTATAGT\n");
    // Zero, one and two edits, a tie, and a word with nothing close.
    CHECK(spelling::solve({{"the", "the", "cat", "car", "thorough"}, {"the", "teh", "caz", "thorgh", "zzzzz"}}) ==
          vector<std::string>{"the", "the", "car", "thorough", "zzzzz"});
}
