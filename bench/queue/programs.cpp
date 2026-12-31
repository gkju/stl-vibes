// Whole algorithms that spend much of their time in a priority queue.
//
//     g++ -std=c++20 -O3 -march=native -Iinclude bench/queue/programs.cpp -o programs
//     taskset -c 2 ./programs [part of a name]
//
// Prints name,library,milliseconds as CSV: medians of up to 9 runs. The libraries take
// turns, and all have to return the same result.
#include "algorithms.hpp"

#include <vibes/fastset.hpp>
#include <vibes/priority_queue.hpp>
#include <vibes/set.hpp>

#include <algorithm>
#include <array>
#include <chrono>
#include <climits>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <queue>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace {

struct with_std { template<class T, class C = std::less<T>> using queue = std::priority_queue<T, std::vector<T>, C>; };
struct with_ours { template<class T, class C = std::less<T>> using queue = vibes::priority_queue<T, std::vector<T>, C>; };

// ---- Timing ----

const char* only = "";
bool chosen(const char* name) { return std::strstr(name, only) != nullptr; }

using contender = std::pair<const char*, std::function<i64()>>;
void time(const char* name, const std::vector<contender>& contenders) {
    static std::size_t turn = 0;
    std::vector<std::vector<double>> times(contenders.size());
    const i64 expected = contenders[0].second();
    double spent = 0;
    for (int round = 0; round < 9 && (round < 3 || spent < 1500); ++round, ++turn)
        for (std::size_t i = 0; i < contenders.size(); ++i) {
            const auto k = (i + turn) % contenders.size();
            // Lets the allocator join what the last one freed before the clock starts.
            void* volatile block = std::malloc(65536);
            std::free(block);
            const auto start = std::chrono::steady_clock::now();
            const i64 result = contenders[k].second();
            const std::chrono::duration<double, std::milli> took = std::chrono::steady_clock::now() - start;
            if (result != expected) { std::fprintf(stderr, "%s: %s has another result\n", name, contenders[k].first); std::exit(1); }
            times[k].push_back(took.count());
            spent += took.count();
        }
    for (std::size_t k = 0; k < contenders.size(); ++k) {
        std::sort(times[k].begin(), times[k].end());
        std::printf("%s,%s,%.3f\n", name, contenders[k].first, times[k][times[k].size() / 2]);
    }
    std::fflush(stdout);
}
// f is called with a library.
template<class F>
void time_both(const char* name, F f) {
    if (chosen(name)) time(name, {{"std", [&] { return f(with_std{}); }}, {"vibes", [&] { return f(with_ours{}); }}});
}
void time_events(const char* name, int sources) {
    if (!chosen(name)) return;
    using by_time = vibes::by<&event::time, std::greater<>>;
    time(name, {{"std", [=] { return events_as_structs<with_std>(sources, 1000000); }},
                {"vibes", [=] { return events_as_structs<with_ours>(sources, 1000000); }},
                {"vibes by time", [=] { return events_as_structs<with_ours, by_time>(sources, 1000000); }}});
}
template<class D>
void time_paths(const char* name, graph (*make)(int), int n, int times) {
    if (!chosen(name)) return;
    const graph g = make(n);
    const auto repeat = [times](auto f) { return [times, f] { i64 sum = 0; for (int i = 0; i < times; ++i) sum += f(); return sum; }; };
    using pair = std::pair<D, int>;
    using ours_by_distance = vibes::priority_queue<entry<D>, std::vector<entry<D>>, vibes::by<&entry<D>::distance, std::greater<>>>;
    std::vector<contender> all{
        {"std", repeat([&] { return dijkstra<with_std, D>(g); })},
        {"vibes", repeat([&] { return dijkstra<with_ours, D>(g); })},
        {"std by distance", repeat([&] { return dijkstra_with_queue<std_queue<entry<D>, later<D>>, D>(g); })},
        {"vibes by distance", repeat([&] { return dijkstra_with_queue<ours_by_distance, D>(g); })},
        {"four children by distance", repeat([&] { return dijkstra_with_queue<four_children<entry<D>, later<D>>, D>(g); })},
        {"std::set", repeat([&] { return dijkstra_with_set<std::set<pair>, D>(g); })},
        {"vibes::set", repeat([&] { return dijkstra_with_set<vibes::set<pair>, D>(g); })},
        {"vibes::fastset", repeat([&] { return dijkstra_with_set<vibes::fastset<pair>, D>(g); })}};
    if constexpr (std::same_as<D, int>) {
        all.push_back({"std packed", repeat([&] { return dijkstra_with_queue<packed<std_queue>, D>(g); })});
        all.push_back({"four children packed", repeat([&] { return dijkstra_with_queue<packed<four_children>, D>(g); })});
    }
    time(name, all);
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1) only = argv[1];
    std::puts("program,library,ms");
    time_paths<int>("Dijkstra 1k random vertices int", random_graph, 1000, 100);
    time_paths<int>("Dijkstra 100k random vertices int", random_graph, 100000, 1);
    time_paths<i64>("Dijkstra 100k random vertices long", random_graph, 100000, 1);
    time_paths<double>("Dijkstra 100k random vertices double", random_graph, 100000, 1);
    time_paths<int>("Dijkstra 90k grid int", grid_graph, 300, 2);
    time_paths<int>("Dijkstra 1M random vertices int", random_graph, 1000000, 1);
    time_paths<i64>("Dijkstra 1M random vertices long", random_graph, 1000000, 1);
    time_paths<int>("Dijkstra 1M grid int", grid_graph, 1000, 1);

    std::vector<unsigned char> cost(600 * 600);
    for (auto& c : cost) c = static_cast<unsigned char>(1 + below(9));
    time_both("A* 600x600 grid", [&]<class L>(L) { return a_star<L>(cost, 600); });

    time_both("Events 100 sources pair", []<class L>(L) { return events_as_pairs<L>(100, 1000000); });
    time_both("Events 10k sources pair", []<class L>(L) { return events_as_pairs<L>(10000, 1000000); });
    time_both("Events 1M sources pair", []<class L>(L) { return events_as_pairs<L>(1000000, 1000000); });
    time_events("Events 100 sources own type", 100);
    time_events("Events 10k sources own type", 10000);
    time_events("Events 1M sources own type", 1000000);

    std::vector<int> ints(2000000);
    for (auto& x : ints) x = static_cast<int>(rng() >> 34);
    const std::vector<float> floats(ints.begin(), ints.end());
    auto rising = ints;
    std::sort(rising.begin(), rising.end());
    const std::vector<int> falling(rising.rbegin(), rising.rend());
    time_both("Top 10 of 2M int", [&]<class L>(L) { return top_k<L>(ints, 10); });
    time_both("Top 1000 of 2M int", [&]<class L>(L) { return top_k<L>(ints, 1000); });
    time_both("Top 100k of 2M float", [&]<class L>(L) { return top_k<L>(floats, 100000); });
    time_both("Top 100 of 2M rising int", [&]<class L>(L) { return top_k<L>(rising, 100); });

    std::vector<i64> few(256), many(500000);
    for (auto& w : few) w = 1 + below(100000);
    for (auto& w : many) w = 1 + below(1000000);
    time_both("Huffman 256 symbols", [&]<class L>(L) { i64 sum = 0; for (int i = 0; i < 2000; ++i) sum += huffman<L>(few); return sum; });
    time_both("Huffman 500k symbols", [&]<class L>(L) { return huffman<L>(many); });

    const auto sorted_lists = [](std::size_t count, std::size_t length) {
        std::vector lists(count, std::vector<int>(length));
        for (auto& list : lists) {
            for (auto& x : list) x = static_cast<int>(rng() >> 34);
            std::sort(list.begin(), list.end());
        }
        return lists;
    };
    const auto lists8 = sorted_lists(8, 100000), lists1000 = sorted_lists(1000, 1000);
    time_both("Merge 8 lists", [&]<class L>(L) { return merge_lists<L>(lists8); });
    time_both("Merge 1000 lists", [&]<class L>(L) { return merge_lists<L>(lists1000); });
    const std::vector<int> part(ints.begin(), ints.begin() + 500000);
    time_both("Running median of 500k", [&]<class L>(L) { return running_median<L>(part); });

    std::vector<std::pair<int, int>> spread(400000);
    for (auto& [i, x] : spread) { i = below(100000); x = below(1000000); }
    time_both("100k queues of about 4 int", [&]<class L>(L) { return many_queues<L>(100000, spread); });
    time_both("Short-lived queues of 3 int", [&]<class L>(L) { return short_lived<L>(part, 3); });
    time_both("Short-lived queues of 30 int", [&]<class L>(L) { return short_lived<L>(part, 30); });
    time_both("Push 2M random int and pop 10", [&]<class L>(L) { return push_all<L>(ints, 10); });
    time_both("Push 2M rising int and pop 10", [&]<class L>(L) { return push_all<L>(rising, 10); });
    time_both("Push 2M falling int and pop 10", [&]<class L>(L) { return push_all<L>(falling, 10); });
    time_both("Push 2M falling int and pop all", [&]<class L>(L) { return push_all<L>(falling, falling.size()); });
    time_both("Build from 2M int", [&]<class L>(L) { return build_from_range<L>(ints); });
}
