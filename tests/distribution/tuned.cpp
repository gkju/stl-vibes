// The whole loop: this program is built with -DVIBES_RECORD and run, tools/profile reads
// the trace and writes choices.hpp, and the program is built again with that file. All
// builds, and the plain one, must print the same sum.
#include <vibes/tuned.hpp>

#include <cstdio>
#include <functional>
#include <random>
#include <string>

namespace {
using random_set = vibes::tuned_set<"random", std::uint32_t>;
using counts = vibes::tuned_map<"counts", int, int, std::greater<int>>;
using pairs = vibes::tuned_set<"queue", std::pair<int, int>>;
using words = vibes::tuned_set<"words", std::string>;
#ifdef CHOSEN
template<class S> constexpr bool fitted = requires(const S& s) { s.outside(); };
static_assert(fitted<random_set> && fitted<counts>); // Both are several times faster than the tree.
static_assert(!fitted<words>);                       // Not a number.
#endif
}

int main(int argc, char**) {
    std::mt19937 rng(static_cast<unsigned>(argc));
    std::uint64_t sum = 0;
    random_set random;
    counts count;
    pairs queue;
    words names{"a", "b"};
    for (int i = 0; i < 200000; ++i) {
        const auto k = static_cast<std::uint32_t>(rng());
        random.insert(k);
        sum += random.count(static_cast<std::uint32_t>(rng()));
        if (const auto at = random.lower_bound(k / 2); at != random.end()) sum += *at;
        if (random.size() > 50000) random.erase(*random.lower_bound(k / 4));
        ++count[static_cast<int>(rng() % 60000)];
        queue.insert({static_cast<int>(i + rng() % 100000), static_cast<int>(rng() % 1000)});
        if (queue.size() > 1000) {
            sum += static_cast<std::uint64_t>((*queue.begin()).first);
            queue.erase(queue.begin());
        }
        if (i % 100 == 0) names.insert(std::to_string(rng() % 1000));
    }
    for (const auto& [k, n] : count) sum = sum * 31 + static_cast<std::uint64_t>(k) * static_cast<std::uint64_t>(n);
    for (const auto& s : names) sum = sum * 31 + s.size();
    std::printf("%llu\n", static_cast<unsigned long long>(sum + names.size()));
}
