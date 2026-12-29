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
};

struct timing {
    const char* type;
    double ns = 0;          // Per call, best of the rounds.
    double outside = 0;     // Share of keys in the tree, at the end of the largest container.
};

inline constexpr const char* types[] = {"std", "eastl", "vibes", "fast", "uniform<>", "uniform<fit>", "quantiles<>", "quantiles<fit>", "dense<>", "dense<fit>", "hash", "fast hash"};
enum type_id { std_, eastl_, vibes_, fast_, uniform_, uniform_fit, quantiles_, quantiles_fit, dense_, dense_fit, hash_, fast_hash_, type_count };

// Calls that depend on the order of the keys. A walk may not, but a recording can't tell.
constexpr bool uses_order(call c) { return c == call::bound || c == call::begin || c == call::last || c == call::forward || c == call::back; }

// Replays every container of a site on each type, and throws if two types disagree. K is
// int, unsigned, long, unsigned long, float, double, int_pair or float_pair.
template<class K>
std::vector<timing> replay_as(const recording&, const site&, const fit&, int rounds);

// The same calls on one type, a tree or one with a distribution, with each allocator.
struct memory_timing {
    const char* allocator;
    double ns = 0;         // Per call, best of the rounds. 0 if it can't make a difference.
    std::size_t bytes = 0; // The most that all containers together had at a time.
};
template<class K>
std::vector<memory_timing> replay_memory_as(const recording&, const site&, const fit&, int type, int rounds);

} // namespace profile
