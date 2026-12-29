// Whole algorithms that spend much of their time in a priority queue.
//
//     g++ -std=c++20 -O3 -march=native -Iinclude bench/queue/programs.cpp -o programs
//     taskset -c 2 ./programs [part of a name]
//
// Prints name,library,milliseconds as CSV: medians of up to 9 runs. The libraries take
// turns, and all have to return the same result.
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

using i64 = long long;
std::mt19937_64 rng(1979);
int below(unsigned n) { return static_cast<int>(rng() % n); }

struct with_std { template<class T, class C = std::less<T>> using queue = std::priority_queue<T, std::vector<T>, C>; };
struct with_ours { template<class T, class C = std::less<T>> using queue = vibes::priority_queue<T, std::vector<T>, C>; };
template<class L, class T> using smallest_first = typename L::template queue<T, std::greater<T>>;

// ---- Shortest paths ----

struct graph { // Neighbours of vertex v are edges[start[v]] to edges[start[v + 1]].
    struct edge { int to, weight; };
    std::vector<int> start;
    std::vector<edge> edges;
    int size() const { return static_cast<int>(start.size()) - 1; }
};
graph build(int n, const std::vector<std::array<int, 3>>& list) {
    graph g;
    g.start.assign(static_cast<std::size_t>(n) + 1, 0);
    for (const auto& e : list) { ++g.start[e[0]]; ++g.start[e[1]]; }
    for (int i = 0, sum = 0; i <= n; ++i) g.start[i] = sum += g.start[i];
    g.edges.resize(list.size() * 2);
    for (const auto& [a, b, w] : list) { g.edges[--g.start[a]] = {b, w}; g.edges[--g.start[b]] = {a, w}; }
    return g;
}
graph random_graph(int n) { // On average 8 neighbours each.
    std::vector<std::array<int, 3>> list;
    for (int i = 0; i < 4 * n; ++i) list.push_back({below(n), below(n), 1 + below(1000)});
    return build(n, list);
}
graph grid_graph(int side) {
    std::vector<std::array<int, 3>> list;
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x) {
            if (x + 1 < side) list.push_back({y * side + x, y * side + x + 1, 1 + below(1000)});
            if (y + 1 < side) list.push_back({y * side + x, y * side + x + side, 1 + below(1000)});
        }
    return build(side * side, list);
}
template<class D>
i64 total(const std::vector<D>& distance) {
    i64 sum = 0;
    for (const D d : distance) sum += d == std::numeric_limits<D>::max() ? 0 : static_cast<i64>(d);
    return sum;
}
// Pushes a vertex again when it gets closer, and skips the outdated entry later.
template<class L, class D>
i64 dijkstra(const graph& g) {
    std::vector<D> distance(g.size(), std::numeric_limits<D>::max());
    smallest_first<L, std::pair<D, int>> queue;
    distance[0] = 0;
    queue.push({0, 0});
    while (!queue.empty()) {
        const auto [d, v] = queue.top();
        queue.pop();
        if (d != distance[v]) continue;
        for (int k = g.start[v]; k < g.start[v + 1]; ++k) {
            const auto [to, weight] = g.edges[k];
            if (d + weight >= distance[to]) continue;
            distance[to] = d + weight;
            queue.push({distance[to], to});
        }
    }
    return total(distance);
}
// Moves a vertex in the set when it gets closer, so every vertex is there once.
template<class Set, class D>
i64 dijkstra_with_set(const graph& g) {
    std::vector<D> distance(g.size(), std::numeric_limits<D>::max());
    Set queue;
    distance[0] = 0;
    queue.insert({0, 0});
    while (!queue.empty()) {
        const int v = (*queue.begin()).second;
        queue.erase(queue.begin());
        for (int k = g.start[v]; k < g.start[v + 1]; ++k) {
            const auto [to, weight] = g.edges[k];
            if (distance[v] + weight >= distance[to]) continue;
            if (distance[to] != std::numeric_limits<D>::max()) queue.erase({distance[to], to});
            distance[to] = distance[v] + weight;
            queue.insert({distance[to], to});
        }
    }
    return total(distance);
}
// From one corner of a grid to the other. The estimate is the Manhattan distance.
template<class L>
i64 a_star(const std::vector<unsigned char>& cost, int side) {
    std::vector<int> best(cost.size(), INT_MAX);
    smallest_first<L, std::tuple<int, int, int>> queue; // estimated total, distance so far, cell
    const auto left = [&](int cell) { return side - 1 - cell % side + side - 1 - cell / side; };
    best[0] = 0;
    queue.push({left(0), 0, 0});
    for (i64 seen = 0; !queue.empty();) {
        const auto [estimate, distance, cell] = queue.top();
        queue.pop();
        if (distance != best[cell]) continue;
        ++seen;
        if (cell == side * side - 1) return distance * i64{1000003} + seen;
        const auto go = [&](int to) {
            const int d = distance + cost[to];
            if (d < best[to]) { best[to] = d; queue.push({d + left(to), d, to}); }
        };
        if (cell % side > 0) go(cell - 1);
        if (cell / side > 0) go(cell - side);
        if (cell % side + 1 < side) go(cell + 1);
        if (cell / side + 1 < side) go(cell + side);
    }
    return -1;
}

// ---- Event simulation: every source schedules its next event when one happens ----

struct random_unit {
    std::uint64_t state = 88172645463325252u;
    double operator()() {
        state ^= state << 13; state ^= state >> 7; state ^= state << 17;
        return static_cast<double>(state >> 11) * 0x1p-53;
    }
};
struct event { // The usual way to write it: an operator that nothing can look into.
    double time;
    int kind, source;
    bool operator<(const event& o) const { return time > o.time; }
};
template<class L>
i64 events_as_pairs(int sources, int steps) {
    smallest_first<L, std::pair<double, int>> queue;
    random_unit random;
    double sum = 0;
    for (int i = 0; i < sources; ++i) queue.push({random(), i});
    for (int i = 0; i < steps; ++i) {
        const auto [now, source] = queue.top();
        queue.pop();
        sum += now;
        queue.push({now + random() * 2, source});
    }
    return static_cast<i64>(sum * 1000);
}
template<class L>
i64 events_as_structs(int sources, int steps) {
    typename L::template queue<event> queue;
    random_unit random;
    double sum = 0;
    for (int i = 0; i < sources; ++i) queue.push({random(), 0, i});
    for (int i = 0; i < steps; ++i) {
        auto e = queue.top();
        queue.pop();
        sum += e.time;
        e.time += random() * 2;
        e.kind ^= 1;
        queue.push(e);
    }
    return static_cast<i64>(sum * 1000);
}

// ---- Others ----

// The k largest values of a stream.
template<class L, class T>
i64 top_k(const std::vector<T>& in, std::size_t k) {
    smallest_first<L, T> queue;
    for (const T x : in) {
        if (queue.size() < k) queue.push(x);
        else if (queue.top() < x) { queue.pop(); queue.push(x); }
    }
    i64 sum = 0;
    for (; !queue.empty(); queue.pop()) sum = sum * 31 + static_cast<i64>(queue.top());
    return sum;
}
template<class L>
i64 huffman(const std::vector<i64>& weights) { // The length of the coded text in bits.
    smallest_first<L, std::pair<i64, int>> queue;
    int nodes = 0;
    for (const i64 w : weights) queue.push({w, nodes++});
    i64 bits = 0;
    while (queue.size() > 1) {
        const auto a = queue.top().first;
        queue.pop();
        const auto b = queue.top().first;
        queue.pop();
        bits += a + b;
        queue.push({a + b, nodes++});
    }
    return bits;
}
template<class L>
i64 merge_lists(const std::vector<std::vector<int>>& in) {
    smallest_first<L, std::pair<int, int>> queue; // value, list
    std::vector<std::size_t> at(in.size());
    for (std::size_t i = 0; i < in.size(); ++i) queue.push({in[i][0], static_cast<int>(i)});
    i64 sum = 0;
    while (!queue.empty()) {
        const auto [x, i] = queue.top();
        queue.pop();
        sum = sum * 31 + x;
        if (++at[i] < in[i].size()) queue.push({in[i][at[i]], i});
    }
    return sum;
}
template<class L>
i64 running_median(const std::vector<int>& in) {
    typename L::template queue<int> low;
    smallest_first<L, int> high;
    i64 sum = 0;
    for (const int x : in) {
        if (low.empty() || x <= low.top()) low.push(x); else high.push(x);
        if (low.size() > high.size() + 1) { high.push(low.top()); low.pop(); }
        else if (high.size() > low.size()) { low.push(high.top()); high.pop(); }
        sum += low.top();
    }
    return sum;
}
template<class L>
i64 many_queues(int count, const std::vector<std::pair<int, int>>& in) {
    std::vector<typename L::template queue<int>> queues(count);
    for (const auto& [i, x] : in) queues[i].push(x);
    i64 sum = 0;
    for (auto& q : queues)
        for (; !q.empty(); q.pop()) sum += q.top();
    return sum;
}
template<class L>
i64 short_lived(const std::vector<int>& in, std::size_t each) {
    i64 sum = 0;
    for (std::size_t i = 0; i + each <= in.size(); i += each) {
        typename L::template queue<int> queue;
        for (std::size_t k = 0; k < each; ++k) queue.push(in[i + k]);
        for (; !queue.empty(); queue.pop()) sum = sum * 31 + queue.top();
    }
    return sum;
}
template<class L>
i64 push_all(const std::vector<int>& in, std::size_t pops) {
    typename L::template queue<int> queue;
    for (const int x : in) queue.push(x);
    i64 sum = 0;
    for (; pops; --pops, queue.pop()) sum = sum * 31 + queue.top();
    return sum;
}
template<class L>
i64 build_from_range(const std::vector<int>& in) { return typename L::template queue<int>(in.begin(), in.end()).top(); }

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
template<class D>
void time_paths(const char* name, graph (*make)(int), int n, int times) {
    if (!chosen(name)) return;
    const graph g = make(n);
    const auto repeat = [times](auto f) { return [times, f] { i64 sum = 0; for (int i = 0; i < times; ++i) sum += f(); return sum; }; };
    using entry = std::pair<D, int>;
    time(name, {{"std", repeat([&] { return dijkstra<with_std, D>(g); })},
                {"vibes", repeat([&] { return dijkstra<with_ours, D>(g); })},
                {"std::set", repeat([&] { return dijkstra_with_set<std::set<entry>, D>(g); })},
                {"vibes::set", repeat([&] { return dijkstra_with_set<vibes::set<entry>, D>(g); })},
                {"vibes::fastset", repeat([&] { return dijkstra_with_set<vibes::fastset<entry>, D>(g); })}});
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
    time_both("Events 100 sources own type", []<class L>(L) { return events_as_structs<L>(100, 1000000); });
    time_both("Events 10k sources own type", []<class L>(L) { return events_as_structs<L>(10000, 1000000); });
    time_both("Events 1M sources own type", []<class L>(L) { return events_as_structs<L>(1000000, 1000000); });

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
