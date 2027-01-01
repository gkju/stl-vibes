#pragma once

// The algorithms that programs.cpp and variants.cpp time. L is a library: L::queue<T, C>
// is its priority queue.

#include <algorithm>
#include <array>
#include <climits>
#include <cstdint>
#include <functional>
#include <limits>
#include <queue>
#include <random>
#include <tuple>
#include <utility>
#include <vector>

namespace {

using i64 = long long;
std::mt19937_64 rng(1979);
int below(unsigned n) { return static_cast<int>(rng() % n); }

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
template<class Queue, class D>
i64 dijkstra_with_queue(const graph& g) {
    std::vector<D> distance(g.size(), std::numeric_limits<D>::max());
    Queue queue;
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
template<class L, class D>
i64 dijkstra(const graph& g) { return dijkstra_with_queue<smallest_first<L, std::pair<D, int>>, D>(g); }

// Faster ways to write the entries of that queue. Vertices with the same distance may come
// in any order, so only the distance has to be compared.
template<class D>
struct entry { D distance; int vertex; };
template<class D>
struct later { bool operator()(const entry<D>& a, const entry<D>& b) const { return a.distance > b.distance; } };
// Both in one number.
template<template<class, class> class Queue>
class packed {
    using number = std::uint64_t;
    Queue<number, std::greater<number>> queue_;
public:
    bool empty() const { return queue_.empty(); }
    entry<int> top() const { return {static_cast<int>(queue_.top() >> 32), static_cast<int>(queue_.top() & 0xffffffff)}; }
    void push(entry<int> x) { queue_.push(static_cast<number>(x.distance) << 32 | static_cast<unsigned>(x.vertex)); }
    void pop() { queue_.pop(); }
};
// A heap with four children per node, as many programs write it by hand.
template<class T, class Later>
class four_children {
    std::vector<T> heap_;
public:
    bool empty() const { return heap_.empty(); }
    const T& top() const { return heap_[0]; }
    void push(T x) {
        auto i = heap_.size();
        heap_.push_back(x);
        for (; i > 0 && Later()(heap_[(i - 1) / 4], x); i = (i - 1) / 4) heap_[i] = heap_[(i - 1) / 4];
        heap_[i] = x;
    }
    void pop() {
        const T x = heap_.back();
        heap_.pop_back();
        const auto n = heap_.size();
        if (n == 0) return;
        std::size_t i = 0;
        for (std::size_t child; (child = 4 * i + 1) < n;) {
            const auto end = std::min(child + 4, n);
            auto best = child;
            for (auto k = child + 1; k < end; ++k) best = Later()(heap_[best], heap_[k]) ? k : best;
            if (!Later()(x, heap_[best])) break;
            heap_[i] = heap_[best];
            i = best;
        }
        heap_[i] = x;
    }
};
template<class T, class Later> using std_queue = std::priority_queue<T, std::vector<T>, Later>;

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
template<class L, class Compare = std::less<event>>
i64 events_as_structs(int sources, int steps) {
    typename L::template queue<event, Compare> queue;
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
    std::uint64_t sum = 0;
    for (; !queue.empty(); queue.pop()) sum = sum * 31 + static_cast<i64>(queue.top());
    return static_cast<i64>(sum);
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
    std::uint64_t sum = 0;
    while (!queue.empty()) {
        const auto [x, i] = queue.top();
        queue.pop();
        sum = sum * 31 + x;
        if (++at[i] < in[i].size()) queue.push({in[i][at[i]], i});
    }
    return static_cast<i64>(sum);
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
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i + each <= in.size(); i += each) {
        typename L::template queue<int> queue;
        for (std::size_t k = 0; k < each; ++k) queue.push(in[i + k]);
        for (; !queue.empty(); queue.pop()) sum = sum * 31 + queue.top();
    }
    return static_cast<i64>(sum);
}
template<class L>
i64 push_all(const std::vector<int>& in, std::size_t pops) {
    typename L::template queue<int> queue;
    for (const int x : in) queue.push(x);
    std::uint64_t sum = 0;
    for (; pops; --pops, queue.pop()) sum = sum * 31 + queue.top();
    return static_cast<i64>(sum);
}
template<class L>
i64 build_from_range(const std::vector<int>& in) { return typename L::template queue<int>(in.begin(), in.end()).top(); }

} // namespace
