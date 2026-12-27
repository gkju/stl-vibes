// Count DNA fragments of length 1, 2, 3, 4, 6, 12 and 18. Uses unordered_map and sort.
// Written from the k-nucleotide and fasta rules of the Computer Language Benchmarks Game:
// one table per length, grown from the default size, keyed by two bits per letter.
#include "classic.hpp"

// Sequence THREE of the fasta program for size n.
std::string make(classic::Rng&, int n) {
    int seed = 42;
    const auto next = [&] { return double(seed = (seed * 3877 + 29573) % 139968) / 139968; };
    for (int i = 0; i < 3 * n; ++i) next(); // Sequence TWO.
    std::string s(5 * std::size_t(n), 'T');
    for (char& c : s) {
        const double r = next();
        if (r < 0.3029549426680) c = 'A';
        else if (r < 0.3029549426680 + 0.1979883004921) c = 'C';
        else if (r < 0.3029549426680 + 0.1979883004921 + 0.1975473066391) c = 'G';
    }
    return s;
}

using Table = dsa::unordered_map<std::uint64_t, int>;
std::uint64_t bits(char c) { return c == 'A' ? 0 : c == 'C' ? 1 : c == 'G' ? 2 : 3; }

Table count(const std::string& s, int k) {
    Table table;
    std::uint64_t key = 0;
    const std::uint64_t mask = (std::uint64_t(1) << 2 * k) - 1;
    for (int i = 0; i < int(s.size()); ++i) {
        key = (key << 2 | bits(s[i])) & mask;
        if (i >= k - 1) ++table[key];
    }
    return table;
}

std::string solve(const std::string& s) {
    std::string out;
    char line[64];
    for (int k : {1, 2}) {
        const Table table = count(s, k);
        std::vector<std::pair<std::uint64_t, int>> rows(table.begin(), table.end());
        dsa::sort(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
            return a.second != b.second ? a.second > b.second : a.first < b.first;
        });
        for (const auto& [key, n] : rows) {
            for (int i = k - 1; i >= 0; --i) out += "ACGT"[key >> 2 * i & 3];
            std::snprintf(line, sizeof line, " %.3f\n", 100.0 * n / double(s.size() - k + 1));
            out += line;
        }
        out += '\n';
    }
    for (const std::string word : {"GGT", "GGTA", "GGTATT", "GGTATTTTAATT", "GGTATTTTAATTTATAGT"}) {
        const Table table = count(s, int(word.size()));
        std::uint64_t key = 0;
        for (char c : word) key = key << 2 | bits(c);
        const auto it = table.find(key);
        out += std::to_string(it == table.end() ? 0 : (*it).second) + '\t' + word + '\n';
    }
    return out;
}
CLASSIC_MAIN
