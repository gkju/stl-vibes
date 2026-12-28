#pragma once
// The types a trace is replayed on, and what was measured for the ones that are given a
// distribution. Built once per kind of key, because there are many combinations.
#include "trace.hpp"

namespace profile {
using int_pair = std::pair<int, int>;
using float_pair = std::pair<float, int>;

// What the generated header would write as template arguments. Codes as in the trace.
struct fit {
    u64 lo = 0, hi = 0;      // Of the inserted keys.
    u64 knots[33] = {};      // Quantiles of the inserted keys.
    std::size_t expected = 0; // Usual size.
    bool dense = false;       // Whether a bitmap over the whole range is reasonable.
    bool split = false;       // Whether a part of the range is dense and the rest is not.
    u64 from = 0, to = 0;     // The first code of that part, and the first one after it.
};

struct timing {
    const char* type;
    double ns = 0;          // Per call, best of the rounds.
    double outside = 0;     // Share of keys in the tree, at the end of the largest container.
};

inline constexpr const char* types[] = {"std", "eastl", "vibes", "fast", "uniform<>", "uniform<fit>", "quantiles<>", "quantiles<fit>", "dense<>", "dense<fit>", "split<fit>"};
enum type_id { std_, eastl_, vibes_, fast_, uniform_, uniform_fit, quantiles_, quantiles_fit, dense_, dense_fit, split_fit, type_count };

// Replays every container of a site on each type, and throws if two types disagree. K is
// int, unsigned, long, unsigned long, float, double, int_pair or float_pair.
template<class K>
std::vector<timing> replay_as(const recording&, const site&, const fit&, int rounds);

} // namespace profile
