// Spelling correction: the most frequent known word within one edit, else within two.
// Uses unordered_map. Written from the method in https://norvig.com/spell-correct.html
#include "classic.hpp"
struct Problem { std::vector<std::string> text, typos; };

template<class F>
void edits(const std::string& w, F f) {
    std::string e;
    for (std::size_t i = 0; i <= w.size(); ++i) {
        if (i < w.size()) f((e = w).erase(i, 1));
        if (i + 1 < w.size()) { e = w; std::swap(e[i], e[i + 1]); f(e); }
        for (char c = 'a'; c <= 'z'; ++c) {
            if (i < w.size()) { e = w; e[i] = c; f(e); }
            f((e = w).insert(i, 1, c));
        }
    }
}

// n words of text, then n / 10 words of which most have one typo and a few have two.
Problem make(classic::Rng& rng, int n) {
    Problem p{classic::text(rng, n), {}};
    for (int i = 0; i < n / 10; ++i) {
        std::string w = p.text[classic::below(rng, p.text.size())];
        const int kind = classic::below(rng, 100);
        for (int k = kind < 10 ? 0 : kind < 98 ? 1 : 2; k; --k) w[classic::below(rng, w.size())] = char('a' + classic::below(rng, 26));
        p.typos.push_back(w);
    }
    return p;
}

std::vector<std::string> solve(const Problem& in) {
    dsa::unordered_map<std::string, int> count;
    for (const auto& w : in.text) ++count[w];
    std::vector<std::string> out;
    for (const auto& typo : in.typos) {
        std::string best = typo;
        int most = 0;
        const auto consider = [&](const std::string& w) {
            const auto it = count.find(w);
            if (it == count.end()) return;
            const int n = (*it).second;
            if (n > most || (n == most && w < best)) most = n, best = w; // Ties go to the first in the alphabet.
        };
        consider(typo);
        if (!most) edits(typo, consider);
        if (!most) edits(typo, [&](const std::string& w) { edits(w, consider); });
        out.push_back(best);
    }
    return out;
}
CLASSIC_MAIN
