// Which choices make vibes::priority_queue fast on this processor?
//
//     g++ -std=c++20 -O3 -march=native -Iinclude bench/queue/variants.cpp -o variants
//     taskset -c 2 ./variants [part of a workload's name]
//
// Every workload runs with std, the library as it is, and variants that differ from it in
// one choice, in turns. Prints the best time of each as a multiple of the library's time,
// so above 1 is slower than the library, and in the last row the geometric mean. All
// variants have to return the same result. "few 8" is the library again, so its column shows
// how much the timings vary.
#include "algorithms.hpp"
#include "other_lanes.hpp"

#include <vibes/priority_queue.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <queue>
#include <string>

namespace {

namespace ours = vibes::detail::queue;
using ours::tuning;

struct with_std { template<class T, class C = std::less<T>> using queue = std::priority_queue<T, std::vector<T>, C>; };
template<class Tuning>
struct with { template<class T, class C = std::less<T>> using queue = ours::vector_queue<T, std::vector<T>, C, Tuning>; };
template<class Tuning, template<class> class Lanes>
struct with_lanes {
    template<class T, class C = std::less<T>>
    using queue = ours::vector_queue<T, std::vector<T>, C, Tuning, Lanes<typename ours::store<T, C>::code>>;
};

struct one_register : tuning { static constexpr std::size_t registers = 1; };
struct two_registers : tuning { static constexpr std::size_t registers = 2; };
struct four_registers : tuning { static constexpr std::size_t registers = 4; };
struct few_1 : tuning { static constexpr std::size_t few = 1; };
struct few_4 : tuning { static constexpr std::size_t few = 4; };
struct few_8 : tuning { static constexpr std::size_t few = 8; };
struct call : tuning { static constexpr bool inlines = !tuning::inlines; };
struct gap : tuning { static constexpr bool keeps_gap = !tuning::keeps_gap; };
struct prepend : tuning { static constexpr bool prepends = !tuning::prepends; };
struct aligned : tuning { static constexpr std::size_t aligned_nodes = 1; };
struct never_far : tuning { static constexpr std::size_t far = std::size_t(-1); };
struct always_far : tuning { static constexpr std::size_t far = 0; };
struct far_away : tuning { static constexpr std::size_t far = 1 << 20; };

template<class... L> struct list {};
using contenders = list<with_std, with<tuning>, with<one_register>, with<two_registers>, with<four_registers>, with<few_1>, with<few_4>, with<few_8>,
                        with<gap>, with<call>, with<prepend>, with<aligned>, with<never_far>, with<always_far>, with<far_away>,
                        with_lanes<four_registers, ours::avx2_lanes>, with_lanes<tuning, ours::plain_lanes>>;
constexpr const char* names[] = {"std", "library", "1 reg", "2 regs", "4 regs", "few 1", "few 4", "few 8", "!gap", "!inline", "!prepend", "aligned",
                                 "no pref", "all pref", "far pref", "AVX2", "plain"};
constexpr std::size_t count = std::size(names);

const char* only = "";
double logs[count];
int rows = 0;

// A function of its own for every library, so that one doesn't change how others are compiled.
template<class Library, class F>
[[gnu::noinline]] i64 run_with(const F& f) { return f(Library{}); }

template<class F>
void time(const char* name, F f) {
    if (!std::strstr(name, only)) return;
    double best[count];
    std::fill(best, best + count, 1e18);
    i64 expected = 0;
    // As many calls as take 4 ms, and 11 rounds.
    int repeats = 1;
    for (int round = -1; round < 11; ++round) {
        const auto one = [&]<class Library>(std::size_t k) {
            void* volatile block = std::malloc(65536); // See programs.cpp.
            std::free(block);
            i64 result = 0;
            const auto start = std::chrono::steady_clock::now();
            for (int i = 0; i < repeats; ++i) result = run_with<Library>(f);
            const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - start;
            if (round < 0) {
                if (k == 0) expected = result;
                if (k == 1) repeats = std::max(1, static_cast<int>(4 / took.count()));
            } else best[k] = std::min(best[k], took.count() / repeats);
            if (result != expected) { std::fprintf(stderr, "%s: %s has another result\n", name, names[k]); std::exit(1); }
        };
        // Another one goes first in every round.
        const auto run = [&]<class... L, std::size_t... I>(list<L...>, std::index_sequence<I...>) {
            const auto first = round < 0 ? 0 : static_cast<std::size_t>(round) * 5 % count;
            for (std::size_t i = 0; i < count; ++i) ((I == (first + i) % count ? one.template operator()<L>(I) : void()), ...);
        };
        run(contenders{}, std::make_index_sequence<count>{});
    }
    std::printf("%-26s %8.3f", name, best[1]);
    for (std::size_t k = 0; k < count; ++k) {
        std::printf(" %8.2f", best[k] / best[1]);
        logs[k] += std::log(best[k] / best[1]);
    }
    std::puts("");
    std::fflush(stdout);
    ++rows;
}

// Pops one element and pushes a later one, in a queue of n elements. The steps don't repeat.
template<class T>
void time_hold(const char* name, int n) {
    time(name, [n]<class L>(L) {
        std::uint32_t state = 12345;
        const auto step = [&] { state = state * 1664525 + 1013904223; return static_cast<int>(state >> 16); };
        smallest_first<L, T> queue;
        const auto make = [](int x) { if constexpr (std::same_as<T, int>) return x; else return T(x, x & 255); };
        const auto key = [](const T& x) { if constexpr (std::same_as<T, int>) return x; else return static_cast<int>(x.first); };
        for (int i = 0; i < n; ++i) queue.push(make(step()));
        i64 sum = 0;
        for (int i = 0; i < 100000 + n; ++i) {
            const int now = key(queue.top());
            queue.pop();
            queue.push(make((now + step()) & 0x3fffffff));
            sum += now;
        }
        return sum;
    });
}
enum class order { random, leaving, reverse };
template<class T>
void time_fill(const char* name, int n, order how) {
    std::vector<T> in(60000);
    for (int i = 0; auto& x : in) {
        const int k = how == order::random ? static_cast<int>(rng() >> 34) : how == order::leaving ? i : 60000 - i;
        if constexpr (std::same_as<T, int>) x = k; else x = T(k, k & 255);
        ++i;
    }
    time(name, [&]<class L>(L) {
        std::uint64_t sum = 0;
        for (std::size_t at = 0; at + n <= in.size(); at += n) {
            smallest_first<L, T> queue;
            for (int i = 0; i < n; ++i) queue.push(in[at + i]);
            for (; !queue.empty(); queue.pop()) {
                if constexpr (std::same_as<T, int>) sum = sum * 31 + queue.top(); else sum = sum * 31 + static_cast<i64>(queue.top().first);
            }
        }
        return static_cast<i64>(sum);
    });
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1) only = argv[1];
    std::printf("%-26s %8s", "workload", "ms");
    for (const auto* name : names) std::printf(" %8s", name);
    std::puts("");
    using pair = std::pair<double, int>;
    { const graph g = random_graph(1000); time("Dijkstra 1k int", [&]<class L>(L) { return dijkstra<L, int>(g); });
      time("Dijkstra 1k double", [&]<class L>(L) { return dijkstra<L, double>(g); }); }
    { const graph g = random_graph(100000); time("Dijkstra 100k int", [&]<class L>(L) { return dijkstra<L, int>(g); });
      time("Dijkstra 100k double", [&]<class L>(L) { return dijkstra<L, double>(g); });
      time("Dijkstra 100k by distance", [&]<class L>(L) {
          return dijkstra_with_queue<typename L::template queue<entry<double>, vibes::by<&entry<double>::distance, std::greater<>>>, double>(g); }); }
    { const graph g = grid_graph(300); time("Dijkstra 90k grid int", [&]<class L>(L) { return dijkstra<L, int>(g); }); }
    { const graph g = random_graph(1000000); time("Dijkstra 1M int", [&]<class L>(L) { return dijkstra<L, int>(g); }); }
    time("Events 100", []<class L>(L) { return events_as_pairs<L>(100, 100000); });
    time("Events 10k", []<class L>(L) { return events_as_pairs<L>(10000, 100000); });
    time("Events 10k by time", []<class L>(L) { return events_as_structs<L, vibes::by<&event::time, std::greater<>>>(10000, 100000); });
    {
        std::vector<i64> few(256), many(100000);
        for (auto& w : few) w = 1 + below(100000);
        for (auto& w : many) w = 1 + below(1000000);
        time("Huffman 256", [&]<class L>(L) { return huffman<L>(few); });
        time("Huffman 100k", [&]<class L>(L) { return huffman<L>(many); });
        std::vector lists(8, std::vector<int>(20000));
        for (auto& l : lists) { for (auto& x : l) x = static_cast<int>(rng() >> 34); std::sort(l.begin(), l.end()); }
        time("Merge 8 lists", [&]<class L>(L) { return merge_lists<L>(lists); });
        std::vector<int> ints(200000);
        for (auto& x : ints) x = static_cast<int>(rng() >> 34);
        time("Running median", [&]<class L>(L) { return running_median<L>(ints); });
        time("Top 1000", [&]<class L>(L) { return top_k<L>(ints, 1000); });
        std::sort(ints.rbegin(), ints.rend());
        time("Push falling, pop 10", [&]<class L>(L) { return push_all<L>(ints, 10); });
    }
    time_hold<int>("Hold int 1", 1);
    time_hold<int>("Hold int 2", 2);
    time_hold<int>("Hold int 3", 3);
    time_hold<int>("Hold int 8", 8);
    time_hold<int>("Hold int 30", 30);
    time_hold<int>("Hold int 1500", 1500);
    time_hold<int>("Hold int 300k", 300000);
    time_hold<int>("Hold int 3M", 3000000);
    time_hold<pair>("Hold pair 2", 2);
    time_hold<pair>("Hold pair 3", 3);
    time_hold<pair>("Hold pair 8", 8);
    time_hold<pair>("Hold pair 30", 30);
    time_hold<pair>("Hold pair 1500", 1500);
    time_hold<pair>("Hold pair 300k", 300000);
    time_fill<int>("Fill int 4 random", 4, order::random);
    time_fill<int>("Fill int 33 leaving", 33, order::leaving);
    time_fill<int>("Fill int 33 random", 33, order::random);
    time_fill<pair>("Fill pair 4 random", 4, order::random);
    time_fill<pair>("Fill pair 33 leaving", 33, order::leaving);
    time_fill<pair>("Fill pair 33 random", 33, order::random);
    std::printf("%-26s %8s", "geometric mean", "");
    for (const double l : logs) std::printf(" %8.3f", std::exp(l / rows));
    std::puts("");
}
