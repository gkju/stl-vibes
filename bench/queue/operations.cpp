// Nanoseconds per call of a priority queue, for different elements, sizes and patterns.
//
//     g++ -std=c++20 -O3 -march=native -Iinclude bench/queue/operations.cpp -o operations
//     taskset -c 2 ./operations [int | double | pair | wide]
//
// Prints element,pattern,size,library,ns as CSV: the best of several rounds in which the
// libraries take turns. Boost's heap with four children is included if it is installed.
#include <vibes/priority_queue.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <queue>
#include <random>
#include <utility>
#include <vector>
#if __has_include(<boost/heap/d_ary_heap.hpp>)
#include <boost/heap/d_ary_heap.hpp>
#define WITH_BOOST 1
#else
#define WITH_BOOST 0
#endif

namespace {

using clock_type = std::chrono::steady_clock;
double ns_since(clock_type::time_point start) { return std::chrono::duration<double, std::nano>(clock_type::now() - start).count(); }
std::mt19937_64 rng(1979);
std::uint64_t sink = 0;

template<class T> struct element {
    static T make(int key) { return static_cast<T>(key); }
    static int key(T x) { return static_cast<int>(x); }
};
template<class A, class B> struct element<std::pair<A, B>> {
    static std::pair<A, B> make(int key) { return {static_cast<A>(key), key % 1000}; }
    static int key(const std::pair<A, B>& x) { return static_cast<int>(x.first); }
};

// 'random' and 'rising' push n elements, then pop them all. In 'rising', elements are
// pushed in the order in which they leave. 'hold' pops one and pushes a later one, in a
// queue that keeps n elements.
struct result { double push, pop; };
template<class Queue, class T>
result fill_and_empty(const std::vector<T>& in, std::size_t n) {
    result r{0, 0};
    std::size_t calls = 0;
    // Small queues are timed as a group, because reading the clock takes time too.
    const std::size_t group = std::max<std::size_t>(1, 4096 / n);
    for (std::size_t at = 0; at + group * n <= in.size(); at += group * n) {
        std::vector<Queue> queues(group);
        void* volatile block = std::malloc(65536); // See programs.cpp.
        std::free(block);
        auto start = clock_type::now();
        for (std::size_t g = 0; g < group; ++g)
            for (std::size_t i = 0; i < n; ++i) queues[g].push(in[at + g * n + i]);
        r.push += ns_since(start);
        start = clock_type::now();
        for (auto& q : queues)
            for (; !q.empty(); q.pop()) sink += static_cast<std::uint64_t>(element<T>::key(q.top()));
        r.pop += ns_since(start);
        calls += group * n;
    }
    return {r.push / static_cast<double>(calls), r.pop / static_cast<double>(calls)};
}
template<class Queue, class T>
double hold(const std::vector<int>& steps, std::size_t n) {
    Queue q;
    for (std::size_t i = 0; i < n; ++i) q.push(element<T>::make(steps[i]));
    const auto run = [&](std::size_t count) {
        for (std::size_t i = 0; i < count; ++i) {
            const int now = element<T>::key(q.top());
            q.pop();
            q.push(element<T>::make(now + steps[i]));
        }
    };
    run(steps.size()); // The first elements have another distribution than the later ones.
    const auto start = clock_type::now();
    run(steps.size());
    sink += static_cast<std::uint64_t>(element<T>::key(q.top()));
    return ns_since(start) / static_cast<double>(steps.size());
}

template<class T>
void time(const char* name) {
    using later = std::greater<T>;
    using std_queue = std::priority_queue<T, std::vector<T>, later>;
    using our_queue = vibes::priority_queue<T, std::vector<T>, later>;
    // No powers of two: a std::vector is exactly full there, while ours has just grown.
    for (const std::size_t n : {4, 20, 80, 300, 1500, 20000, 300000, 5000000}) {
        const auto total = std::max<std::size_t>(n, 1 << 19);
        std::vector<T> random(total), rising(total);
        for (auto& x : random) x = element<T>::make(static_cast<int>(rng() >> 34));
        for (std::size_t i = 0; i < total; ++i) rising[i] = element<T>::make(static_cast<int>(i));
        // Steps for which the keys of all rounds stay below 2^30.
        const auto most = std::max<std::uint64_t>(100, (std::uint64_t{1} << 28) / total * std::min<std::size_t>(n, 1024) / 4);
        std::vector<int> steps(total);
        for (auto& x : steps) x = static_cast<int>(rng() % most);

        constexpr int libraries = 2 + WITH_BOOST;
        const char* const names[] = {"std", "vibes", "boost"};
        double best[5][3];
        for (auto& row : best) std::fill(std::begin(row), std::end(row), 1e9);
        for (int round = 0; round < (n > 100000 ? 3 : 7); ++round)
            for (int i = 0; i < libraries; ++i) {
                const int k = (i + round) % libraries;
                const auto run = [&]<class Queue>(std::type_identity<Queue>) {
                    const auto a = fill_and_empty<Queue>(random, n), b = fill_and_empty<Queue>(rising, n);
                    const double all[] = {a.push, a.pop, b.push, b.pop, hold<Queue, T>(steps, n)};
                    for (int p = 0; p < 5; ++p) best[p][k] = std::min(best[p][k], all[p]);
                };
                if (k == 0) run(std::type_identity<std_queue>{});
                if (k == 1) run(std::type_identity<our_queue>{});
#if WITH_BOOST
                if (k == 2) run(std::type_identity<boost::heap::d_ary_heap<T, boost::heap::arity<4>, boost::heap::compare<later>>>{});
#endif
            }
        const char* const patterns[] = {"random push", "random pop", "rising push", "rising pop", "hold"};
        for (int p = 0; p < 5; ++p)
            for (int k = 0; k < libraries; ++k) std::printf("%s,%s,%zu,%s,%.2f\n", name, patterns[p], n, names[k], best[p][k]);
        std::fflush(stdout);
    }
}

} // namespace

int main(int argc, char** argv) {
    const char* const only = argc > 1 ? argv[1] : "";
    std::puts("element,pattern,size,library,ns");
    if (std::strstr("int", only)) time<int>("int");
    if (std::strstr("double", only)) time<double>("double");
    if (std::strstr("pair", only)) time<std::pair<int, int>>("pair of int");
    if (std::strstr("wide", only)) time<std::pair<double, int>>("pair of double and int");
    return sink == 42;
}
