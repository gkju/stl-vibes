// What cutting a set into pieces is worth, and what it costs when there is nothing to cut.
//   pieces N share  prints CSV: n, share, type, operation, ns or bytes
// share percent of the keys are whole numbers from a dense range, one in four of them is
// there. The others are uniform over all 32-bit numbers. The lookups have the same mix.
#include <vibes/distset.hpp>
#include <vibes/fastset.hpp>
#include <vibes/fast_unordered.hpp>

#include <malloc.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <random>
#include <set>
#include <vector>

namespace { long heap = 0; }
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic ignored "-Wmismatched-new-delete"
#endif
void* operator new(std::size_t n) {
    void* p = std::malloc(n);
    if (!p) throw std::bad_alloc();
    heap += static_cast<long>(malloc_usable_size(p) + 8);
    return p;
}
void* operator new(std::size_t n, std::align_val_t a) {
    const auto to = static_cast<std::size_t>(a);
    void* p = std::aligned_alloc(to, (n + to - 1) / to * to);
    if (!p) throw std::bad_alloc();
    heap += static_cast<long>(malloc_usable_size(p) + 8);
    return p;
}
void operator delete(void* p) noexcept {
    if (p) heap -= static_cast<long>(malloc_usable_size(p) + 8);
    std::free(p);
}
void operator delete(void* p, std::size_t) noexcept { operator delete(p); }
void operator delete(void* p, std::align_val_t) noexcept { operator delete(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept { operator delete(p); }

namespace {
using K = unsigned;
namespace dist = vibes::dist;
constexpr K first = 1u << 30; // Of the dense range, which ends before 2^30 + 2^21.
constexpr K last = first + (1u << 21);

template<class S>
void time(const char* name, std::size_t n, int share, const std::vector<K>& in, const std::vector<K>& ask) {
    using clock = std::chrono::steady_clock;
    const std::size_t sets = std::max<std::size_t>(1, 65536 / n);
    const auto print = [&](const char* what, double v) { std::printf("%zu,%d,%s,%s,%.4g\n", n, share, name, what, v); };
    const auto clocked = [&](std::size_t calls, auto f) {
        double best = 1e99;
        for (int again = 0; again < 7; ++again) {
            const auto t = clock::now();
            f();
            best = std::min(best, std::chrono::duration<double, std::nano>(clock::now() - t).count() / static_cast<double>(calls));
        }
        return best;
    };
    std::vector<std::unique_ptr<S>> all(sets);
    long before = 0;
    print("insert", clocked(sets * n, [&] {
        for (auto& s : all) s.reset();
        before = heap;
        for (std::size_t i = 0; i < sets; ++i) {
            all[i] = std::make_unique<S>();
            for (std::size_t j = 0; j < n; ++j) all[i]->insert(in[i * n + j]);
        }
    }));
    print("bytes", static_cast<double>(heap - before) / static_cast<double>(sets * n));
    std::size_t sum = 0;
    print("find", clocked(ask.size(), [&] { for (std::size_t i = 0; i < ask.size(); ++i) sum += all[i / n % sets]->contains(ask[i]); }));
    print("find_waiting", clocked(ask.size(), [&] {
        std::size_t wait = 0;
        for (std::size_t i = 0; i < ask.size(); ++i) {
            wait = all[i / n % sets]->contains(ask[i] + static_cast<K>(wait));
            asm volatile("" : "+r"(wait)); // The compiler must not know that it is 0 or 1.
            sum += wait;
            wait >>= 1;
        }
    }));
    if constexpr (requires(S s) { s.lower_bound(K()); }) {
        print("lower_bound", clocked(ask.size(), [&] { for (std::size_t i = 0; i < ask.size(); ++i) { const auto at = all[i / n % sets]->lower_bound(ask[i]); sum += at == all[i / n % sets]->end() ? 0 : *at; } }));
    }
    print("replace", clocked(sets * n, [&] {
        for (std::size_t i = 0; i < sets; ++i) for (std::size_t j = 0; j < n; ++j) {
            sum += all[i]->erase(in[i * n + j]);
            all[i]->insert(in[i * n + j]);
        }
    }));
    asm volatile("" : : "r"(sum));
}
} // namespace

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    const std::size_t n = std::strtoull(argv[1], nullptr, 10), total = std::max<std::size_t>(n, 65536);
    const int share = std::atoi(argv[2]);
    std::mt19937 rng(7);
    const auto width = static_cast<K>(std::max<std::size_t>(64, 4 * n * static_cast<std::size_t>(share) / 100));
    const auto key = [&] { return static_cast<int>(rng() % 100) < share ? first + rng() % width : static_cast<K>(rng()); };
    std::vector<K> in, ask;
    for (std::size_t i = 0; i < total / n; ++i) {
        std::set<K> own;
        std::vector<K> order;
        while (own.size() < n) if (const K k = key(); own.insert(k).second) order.push_back(k);
        in.insert(in.end(), order.begin(), order.end());
    }
    for (std::size_t i = 0; i < 4 * total; ++i) ask.push_back(i % 2 ? key() : in[i / n * n % total + rng() % n]); // From the set it is asked of.
    using uniform = dist::uniform<>;
    using pieces = dist::split<uniform, dist::from<first, dist::dense<>>, dist::from<last, uniform>>;
    using cut = dist::split<uniform, dist::from<first, uniform>, dist::from<last, uniform>>;
    time<vibes::fastset<K>>("fast", n, share, in, ask);
    time<vibes::fastfast_unordered_set<K>>("hash", n, share, in, ask);
    time<vibes::distset<K, uniform>>("uniform", n, share, in, ask);
    time<vibes::distset<K, dist::quantiles<>>>("quantiles", n, share, in, ask);
    time<vibes::distset<K, dist::dense<>>>("dense", n, share, in, ask);
    time<vibes::distset<K, cut>>("cut", n, share, in, ask);
    time<vibes::distset<K, pieces>>("pieces", n, share, in, ask);
}
