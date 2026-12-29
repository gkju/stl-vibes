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
using words = vibes::tuned_set<"words", std::string>;
#ifdef CHOSEN
template<class S> constexpr bool fitted = requires(const S& s) { s.outside(); };
#ifdef CHECK_SPEED
static_assert(fitted<random_set> && fitted<counts> && fitted<times> && fitted<events>); // All are several times faster than the tree.
#endif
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
        const double whole = static_cast<double>(rng()) / 4; // Apart, or the compiler may call rng in another order.
        const double at = whole + static_cast<double>(rng() % 1000) / 1024;
        time.insert(at);
        if (const auto next = time.upper_bound(at / 3); next != time.end()) sum += static_cast<std::uint64_t>(*next * 2);
        event[{static_cast<float>(rng() % 1000000) / 64, static_cast<int>(rng() % 3)}] = i;
        sum += event.count({static_cast<float>(rng() % 1000000) / 64, 0});
        if (i % 100 == 0) names.insert(std::to_string(rng() % 1000));
    }
    for (const auto& [k, n] : count) sum = sum * 31 + static_cast<std::uint64_t>(k) * static_cast<std::uint64_t>(n);
    for (const auto& s : names) sum = sum * 31 + s.size();
    std::printf("%llu\n", static_cast<unsigned long long>(sum + names.size()));
}
