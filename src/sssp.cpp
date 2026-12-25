#include "api.h"
#include "queues.h"

namespace vibes {
// Callers validate CSR, signed 32-bit shape and node IDs, uint32 weights.
// Every tentative distance fits: at most n edges times UINT32_MAX.
struct Problem {
    int n;
    const int *offset, *dest;
    const Id* weight;
    int source;
    Key *dist, *stats;
    Id* events;
    template<bool profile, class Queue>
    void solve(Queue queue) const {
        std::fill_n(dist, n, infinity);
        dist[source] = 0;
        queue.push({0, static_cast<Id>(source)});
        Key pushes = 0, stale = 0, spills = 0, size = 1, peak = 1;
        while (!queue.empty()) {
            auto [key, u] = queue.pop();
            if constexpr (profile) --size;
            if (dist[u] != key) {
                if constexpr (profile) ++stale;
                continue;
            }
            for (int p = offset[u]; p < offset[u + 1]; ++p) {
                Id v = dest[p];
                Key candidate = key + weight[p];
                if (candidate < dist[v]) {
                    dist[v] = candidate;
                    bool spill = queue.push({candidate, v});
                    if constexpr (profile) {
                        // Each edge of a settled node is scanned once.
                        events[pushes++] = weight[p];
                        spills += spill;
                        peak = std::max(peak, ++size);
                    }
                }
            }
        }
        if constexpr (profile) {
            stats[0] = pushes; stats[1] = stale;
            stats[2] = spills; stats[3] = peak;
        }
    }
    template<bool profile>
    int dispatch(int algorithm, Id width) const {
        switch (algorithm) {
            case 0: solve<profile>(Heap{}); break;
            case 1: solve<profile>(FourHeap{}); break;
            case 2: solve<profile>(Radix{}); break;
            case 3: solve<profile>(Window(width)); break;
            case 4: solve<profile>(Adaptive{}); break;
            default: return -1;
        }
        return 0;
    }
};
} // namespace vibes

extern "C" V_EXPORT int sssp(int algo, unsigned width, int n, const int* offsets,
    const int* dest, const unsigned* weights, int source, std::uint64_t* out,
    std::uint64_t* stats, unsigned* events) noexcept {
    try {
        if (source < 0 || source >= n || (events && !stats)) return -1;
        vibes::Problem problem{n, offsets, dest, weights, source, out, stats, events};
        return events ? problem.dispatch<true>(algo, width) : problem.dispatch<false>(algo, width);
    } catch (...) { return -2; }
}
