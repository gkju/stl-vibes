#pragma once
// Inputs, timing and output shared by the programs. usage: program <n> <inputs>
// Solves each generated input once. Prints one digest per input to stdout, and the
// seconds spent solving, without input generation, to stderr.
#include <array>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <list>
#include <numeric>
#include <queue>
#include <random>
#include <string>
#include <utility>
#include <vector>
#include "containers.hpp"

namespace classic {
using u64 = std::uint64_t;
using i64 = std::int64_t;
using Rng = std::mt19937_64;

// The standard distributions differ between libraries, so draw by hand.
inline int below(Rng& rng, u64 n) { return int(rng() % n); }
inline double unit(Rng& rng) { return double(rng() >> 11) * 0x1p-53; }
// Rank below n with frequency about 1 / (rank + 1), as words have in text.
inline int zipf(Rng& rng, int n) { return int(std::pow(double(n), unit(rng))) - 1; }

inline std::vector<std::string> vocabulary(Rng& rng, int n) {
    std::vector<std::string> words(n);
    for (auto& w : words)
        for (int k = 2 + below(rng, 10); k; --k) w += char('a' + below(rng, 26));
    return words;
}
// n words of synthetic text over a vocabulary that grows with the square root of n.
inline std::vector<std::string> text(Rng& rng, int n) {
    const auto known = vocabulary(rng, 40 * int(std::sqrt(n)));
    std::vector<std::string> words(n);
    for (auto& w : words) w = known[zipf(rng, int(known.size()))];
    return words;
}

inline void digest(u64& h, i64 x) { h = (h ^ u64(x)) * 1099511628211u; }
inline void digest(u64& h, const std::string& s) { for (char c : s) digest(h, c); digest(h, i64(s.size())); }
template<class A, class B> void digest(u64& h, const std::pair<A, B>& p);
template<class T> void digest(u64& h, const std::vector<T>& v) { for (const auto& x : v) digest(h, x); digest(h, i64(v.size())); }
template<class A, class B> void digest(u64& h, const std::pair<A, B>& p) { digest(h, p.first); digest(h, p.second); }

template<class Make, class Solve>
int run(int argc, char** argv, Make make, Solve solve) {
    if (argc != 3) return std::fprintf(stderr, "usage: %s <n> <inputs>\n", argv[0]), 2;
    const int n = std::atoi(argv[1]), count = std::atoi(argv[2]);
    Rng rng(1979);
    std::vector<decltype(make(rng, n))> inputs;
    for (int i = 0; i < count; ++i) inputs.push_back(make(rng, n));
    std::vector<decltype(solve(inputs[0]))> answers;
    answers.reserve(count);
    const auto start = std::chrono::steady_clock::now();
    for (const auto& in : inputs) answers.push_back(solve(in));
    const std::chrono::duration<double> spent = std::chrono::steady_clock::now() - start;
    for (const auto& a : answers) { u64 h = 14695981039346656037u; digest(h, a); std::printf("%016llx\n", (unsigned long long)h); }
    std::fprintf(stderr, "seconds %.6f\n", spent.count());
    return 0;
}
} // namespace classic

// The test includes every program in one file and supplies its own main.
#ifdef CLASSIC_TEST
#define CLASSIC_MAIN
#else
#define CLASSIC_MAIN int main(int argc, char** argv) { return classic::run(argc, argv, make, solve); }
#endif
