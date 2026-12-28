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
using times = vibes::tuned_set<"times", double>;
using events = vibes::tuned_map<"events", std::pair<float, int>, int>;
using mixed = vibes::tuned_set<"mixed", int>; // Mostly small numbers, and some large ones.
using mixed_down = vibes::tuned_map<"mixed_down", std::int64_t, int, std::greater<std::int64_t>>;
using words = vibes::tuned_set<"words", std::string>;
#ifdef CHOSEN
template<class S> constexpr bool fitted = requires(const S& s) { s.outside(); };
static_assert(fitted<random_set> && fitted<counts> && fitted<times> && fitted<events>); // All are several times faster than the tree.
static_assert(fitted<mixed> && fitted<mixed_down>);
static_assert(!fitted<words>);                       // Not a number.
#endif
}

int main(int argc, char**) {
    std::mt19937 rng(static_cast<unsigned>(argc));
    std::uint64_t sum = 0;
    random_set random;
    counts count;
    pairs queue;
    times time;
    events event;
    mixed mix;
    mixed_down down;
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
        const double at = static_cast<double>(rng()) / 4 + static_cast<double>(rng() % 1000) / 1024;
        time.insert(at);
        if (const auto next = time.upper_bound(at / 3); next != time.end()) sum += static_cast<std::uint64_t>(*next * 2);
        event[{static_cast<float>(rng() % 1000000) / 64, static_cast<int>(rng() % 3)}] = i;
        sum += event.count({static_cast<float>(rng() % 1000000) / 64, 0});
        const int m = static_cast<int>(rng() % 10 ? rng() % 40000 : rng());
        mix.insert(m);
        if (const auto next = mix.lower_bound(static_cast<int>(rng() % 40000)); next != mix.end()) sum += static_cast<std::uint64_t>(*next);
        sum += mix.erase(static_cast<int>(rng() % 40000));
        down[m] += i;
        if (const auto next = down.lower_bound(m - 1); next != down.end()) sum += static_cast<std::uint64_t>(next->first);
        sum += down.erase(static_cast<int>(rng() % 40000));
        if (i % 100 == 0) names.insert(std::to_string(rng() % 1000));
    }
    for (const auto& [k, n] : count) sum = sum * 31 + static_cast<std::uint64_t>(k) * static_cast<std::uint64_t>(n);
    for (const int k : mix) sum = sum * 31 + static_cast<std::uint64_t>(k);
    for (const auto& [k, n] : down) sum = sum * 31 + static_cast<std::uint64_t>(k) * static_cast<std::uint64_t>(n);
    for (const auto& s : names) sum = sum * 31 + s.size();
    std::printf("%llu\n", static_cast<unsigned long long>(sum + names.size()));
}
