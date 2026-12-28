// Build the same test against two physically separate header trees. Include
// paths are relative inside these headers. No flags differ between variants.
#define vibes original
#include <base/vibes/fastmap.hpp>
#include <base/vibes/fastset.hpp>
#include <base/vibes/map.hpp>
#include <base/vibes/set.hpp>
#include <base/vibes/unordered.hpp>
#undef vibes
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <vibes/unordered.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <random>
#include <set>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#ifdef _WIN32
#include <windows.h>
#else
#include <sched.h>
#endif

using namespace std::chrono;
using u64 = std::uint64_t;
constexpr int queries = 65536;
template<class K> K key(int i) {
    K x = static_cast<K>(i * 0xd6e8feb86659fd93ULL);
    return x ^ (x >> (sizeof(K) * 4));
}

template<bool Read, bool Batch, class T, class K>
#ifdef _MSC_VER
__declspec(noinline)
#else
__attribute__((noinline))
#endif
u64 lookup(const T& t, const K* q) {
    if constexpr (Batch) return t.count_present({q, queries});
    u64 sum = 0;
    for (int i = 0; i < queries; ++i) {
        if constexpr (!Read) sum += t.contains(q[i]);
        else {
            auto it = t.find(q[i]);
            if (it != t.end()) sum += it->second;
        }
    }
    return sum;
}

template<bool Read, bool Batch, class T, class K>
double measure(const T& t, const K* q, int reps, u64 expected) {
    const auto start = steady_clock::now();
    u64 sum = 0;
    for (int r = 0; r < reps; ++r) {
        std::atomic_signal_fence(std::memory_order_seq_cst);
        sum += lookup<Read, Batch>(t, q);
    }
    const auto stop = steady_clock::now();
    if (sum != expected * reps) std::abort();
    return duration<double, std::nano>(stop - start).count() / (queries * reps);
}

template<class T, class K>
void build(T& t, int n) {
    if constexpr (requires { t.reserve(n); }) t.reserve(n);
    for (int i = 0; i < n; ++i) {
        if constexpr (requires { t.try_emplace(K{}, K{}); }) t.try_emplace(key<K>(i), i + 1);
        else t.insert(key<K>(i));
    }
}

template<class K, class A, class B, class S, bool Read = false>
void test(int n, int hit, int rounds, bool standard) {
    std::vector<K> buffer(queries + 64 / sizeof(K));
    auto* q = buffer.data() + ((-reinterpret_cast<std::uintptr_t>(buffer.data()) & 63) / sizeof(K));
    std::mt19937 rng(42);
    u64 expected = 0;
    for (int i = 0; i < queries; ++i) {
        const int id = rng() % n;
        const bool present = static_cast<int>(rng() % 100) < hit;
        q[i] = key<K>(present ? id : n + id);
        if (present) expected += Read ? id + 1 : 1;
    }
    A a;
    B b;
    S s;
    build<A, K>(a, n);
    build<B, K>(b, n);
    if (standard) build<S, K>(s, n);
    constexpr bool batch = !Read && requires { b.count_present({q, queries}); };
    auto run = [&](int v, int reps) {
        if (v == 0) return measure<Read, false>(a, q, reps, expected);
        if (v == 1) return measure<Read, false>(b, q, reps, expected);
        if constexpr (batch) {
            if (v == 2) return measure<false, true>(b, q, reps, expected);
        }
        return measure<Read, false>(s, q, reps, expected);
    };
    int order[] = {0, 1, batch ? 2 : 3, 3}, reps[4]{};
    const int count = 2 + batch + standard;
    for (int j = 0; j < count; ++j) {
        const int v = order[j];
        run(v, 1);
        reps[v] = std::clamp(int(4e6 / (queries * run(v, 1))), 1, 128);
    }
    for (int r = 0; r < rounds; ++r) {
        // Each pair of rounds runs the same random permutation in reverse.
        if (r % 2 == 0) std::shuffle(order, order + count, rng);
        else std::reverse(order, order + count);
        double times[4]{};
        for (int i = 0; i < count; ++i) {
            const int v = order[i];
            times[v] = run(v, reps[v]);
        }
        std::printf("%.5f,%.5f,%.5f,%.5f\n", times[0], times[1], times[2], times[3]);
    }
}

template<class K>
int select_case(std::string_view name, int n, int hits, int rounds, bool standard) {
#define SET(T, Ref) if (name == #T) test<K, original::T<K>, vibes::T<K>, std::Ref<K>>(n, hits, rounds, standard)
#define MAP(T, Ref) if (name == #T || name == #T ".contains") { \
    using A = original::T<K, K>; using B = vibes::T<K, K>; using S = std::Ref<K, K>; \
    if (name == #T) test<K, A, B, S, true>(n, hits, rounds, standard); \
    else test<K, A, B, S>(n, hits, rounds, standard); }
    SET(fastset, set);
    else SET(set, set);
    else SET(unordered_set, unordered_set);
    else MAP(fastmap, map)
    else MAP(map, map)
    else MAP(unordered_map, unordered_map)
    else return 2;
    return 0;
}

int main(int argc, char** argv) {
    if (argc != 8) return 2;
#ifdef _WIN32
    const int cpu = std::atoi(argv[7]);
    if (cpu < 0 || cpu >= 64 || !SetProcessAffinityMask(GetCurrentProcess(), DWORD_PTR{1} << cpu) ||
        GetCurrentProcessorNumber() != static_cast<DWORD>(cpu)) return 3;
#else
    cpu_set_t mask;
    if (sched_getaffinity(0, sizeof(mask), &mask) || CPU_COUNT(&mask) != 1 ||
        sched_getcpu() != std::atoi(argv[7])) return 3;
#endif
    const auto fn = std::atoi(argv[2]) == 32 ? select_case<std::uint32_t> : select_case<u64>;
    return fn(argv[1], std::atoi(argv[3]), std::atoi(argv[4]), std::atoi(argv[5]), std::atoi(argv[6]));
}
