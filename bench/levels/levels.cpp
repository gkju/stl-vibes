// std against vibes in one program, for comparing builds with different -march.
// usage: levels [part of a row's name] [rounds]
// -DPART=1, 2 or 3 builds only the ordered containers, the hash tables or the algorithms.
// Prints CSV rows: what, elements, ns with std, ns with vibes, cycles with std, cycles
// with vibes, all per operation. The cycles are 0 if the system does not count them.
#ifndef PART
#define PART 0
#endif
#include <vibes/algorithm.hpp>
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/map.hpp>
#include <vibes/numeric.hpp>
#include <vibes/set.hpp>
#include <vibes/unordered.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <map>
#include <numeric>
#include <random>
#include <set>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>
#ifdef __linux__
#include <linux/perf_event.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

template<class T> void keep(const T& x) { asm volatile("" : : "g"(&x) : "memory"); }

static const char* only = "";
static int rounds = 15;
static std::mt19937_64 rng(7);

// Counts in user mode only, which ordinary users may do on most systems.
static int counter = -1;
static void open_counter() {
#ifdef __linux__
    perf_event_attr a{};
    a.size = sizeof a;
    a.type = PERF_TYPE_HARDWARE;
    a.config = PERF_COUNT_HW_CPU_CYCLES;
    a.exclude_kernel = a.exclude_hv = 1;
    counter = static_cast<int>(syscall(SYS_perf_event_open, &a, 0, -1, -1, 0));
#endif
}
static long long cycles() {
    long long n = 0;
#ifdef __linux__
    if (counter >= 0 && read(counter, &n, sizeof n) != sizeof n) n = 0;
#endif
    return n;
}

struct cost { double ns, cycles; };
// Both sides take turns. make(which) returns a function that does 'ops' operations.
// Setting up happens outside the clock.
template<class Std, class Ours>
void row(const std::string& what, std::size_t n, double ops, Std std_run, Ours our_run) {
    if (!std::strstr(what.c_str(), only)) return;
    std::vector<cost> a, b;
    const auto once = [&](auto& run) {
        run(true); // Prepare.
        // glibc joins the small blocks that std frees at some later time. Not in ours.
        void* p = std::malloc(65536);
        asm volatile("" : "+r"(p));
        std::free(p);
        const auto c = cycles();
        const auto t = std::chrono::steady_clock::now();
        run(false);
        const std::chrono::duration<double, std::nano> d = std::chrono::steady_clock::now() - t;
        return cost{d.count() / ops, static_cast<double>(cycles() - c) / ops};
    };
    for (int r = 0; r < rounds; ++r) {
        if (r % 2) { a.push_back(once(std_run)); b.push_back(once(our_run)); }
        else { b.push_back(once(our_run)); a.push_back(once(std_run)); }
    }
    const auto median = [](std::vector<cost>& v, double cost::*m) {
        std::sort(v.begin(), v.end(), [m](const cost& x, const cost& y) { return x.*m < y.*m; });
        return v[v.size() / 2].*m;
    };
    std::printf("%s,%zu,%.4g,%.4g,%.4g,%.4g\n", what.c_str(), n, median(a, &cost::ns), median(b, &cost::ns),
                median(a, &cost::cycles), median(b, &cost::cycles));
    std::fflush(stdout);
}

// Distinct for distinct i. Multiples of a constant alone are evenly spaced. The processor learns
// the branches that std takes on those, and std looks faster than it is.
template<class K>
K key(std::uint64_t i) {
    std::uint64_t h = (i + 1) * 0x9e3779b97f4a7c15;
    if constexpr (sizeof(K) == 4) {
        auto x = static_cast<std::uint32_t>(i + 1) * 0x9e3779b9u;
        x = (x ^ x >> 16) * 0x85ebca6bu;
        x = (x ^ x >> 13) * 0xc2b2ae35u;
        return static_cast<K>(x ^ x >> 16);
    }
    h = (h ^ h >> 30) * 0xbf58476d1ce4e5b9;
    h = (h ^ h >> 27) * 0x94d049bb133111eb;
    h ^= h >> 31;
    if constexpr (std::is_same_v<K, std::string>) return "key" + std::to_string(h >> 24);
    else if constexpr (std::is_floating_point_v<K>) return static_cast<K>(h >> 20) / 1024;
    else return static_cast<K>(h >> 4);
}
template<class C>
void put(C& c, const typename C::key_type& k) {
    if constexpr (requires { typename C::mapped_type; }) c[k] = 1;
    else c.insert(k);
}

constexpr std::size_t asked = 4096;

// Lookups of which half succeed, lookups that wait for the one before, growing from
// empty and destroying, and replacing one element after the other.
template<class Std, class Ours>
void container(const std::string& name, bool ordered) {
    using K = typename Std::key_type;
    if (!std::strstr(name.c_str(), only) && !std::strstr(only, name.c_str())) return;
    for (std::size_t n : {std::size_t{4}, std::size_t{16}, std::size_t{100}, std::size_t{2000}, std::size_t{100000}}) {
        // Small ones many at once, so that the CPU doesn't learn one by heart.
        const std::size_t many = std::max<std::size_t>(1, 2000 / n);
        std::vector<K> present, absent;
        for (std::size_t i = 0; i < n * many; ++i) {
            present.push_back(key<K>(2 * i));
            absent.push_back(key<K>(2 * i + 1));
        }
        std::vector<std::pair<std::uint32_t, K>> q(asked);
        const auto choose = [&] {
            for (auto& [c, k] : q) {
                const std::uint64_t x = rng();
                c = static_cast<std::uint32_t>((x >> 8) % many);
                k = (x & 1 ? present : absent)[c * n + (x >> 24) % n];
            }
        };
        const auto fill = [&]<class C>(std::vector<C>& all) {
            for (std::size_t c = 0; c < many; ++c) for (std::size_t i = 0; i < n; ++i) put(all[c], present[c * n + i]);
        };
        std::vector<Std> s(many);
        std::vector<Ours> o(many);
        fill(s);
        fill(o);
        const auto find = [&](auto& all) { return [&](bool prepare) {
            if (prepare) return choose();
            std::size_t hits = 0;
            for (const auto& [c, k] : q) hits += all[c].contains(k);
            keep(hits);
        }; };
        row(name + " find", n, asked, find(s), find(o));
        const auto chain = [&](auto& all) { return [&](bool prepare) {
            if (prepare) return choose();
            std::size_t at = 0;
            for (std::size_t i = 0; i < asked; ++i) {
                const auto& [c, k] = q[at];
                bool there;
                if constexpr (requires { all[c].lower_bound(k); }) there = all[c].lower_bound(k) != all[c].end();
                else there = all[c].find(k) != all[c].end();
                at = (i * 5 + there) % asked;
            }
            keep(at);
        }; };
        row(name + (ordered ? " lower_bound chain" : " find chain"), n, asked, chain(s), chain(o));
        const auto grow = [&]<class C>(std::vector<C>*) { return [&](bool prepare) {
            if (prepare) return;
            std::vector<C> all(many);
            fill(all);
            keep(all);
        }; };
        row(name + " grow", n, static_cast<double>(n * many), grow(&s), grow(&o));
        // The sets end up as they were after two runs.
        const auto churn = [&](auto& all) { return [&, back = false](bool prepare) mutable {
            if (prepare) return;
            const auto& from = back ? absent : present;
            const auto& to = back ? present : absent;
            for (std::size_t i = 0, j = 0; i < from.size(); ++i, j += 1231) {
                j %= from.size();
                all[j / n].erase(from[j]);
                put(all[j / n], to[j]);
            }
            back = !back;
        }; };
        if (n * many % 1231) row(name + " replace", n, static_cast<double>(n * many), churn(s), churn(o));
    }
}

template<class T>
void algorithms(const std::string& type) {
    for (std::size_t n : {5, 8, 16, 30, 100, 1000, 100000}) {
        const std::size_t many = std::max<std::size_t>(1, 4000 / n); // Different arrays in a row.
        std::vector<T> in(n * many), other, work, out(2 * n * many + 64), sought(16 * many); // Sixteen keys and one place for each array.
        std::vector<std::size_t> place(many);
        // Few enough values that some repeat.
        std::uint64_t maximum = sizeof(T) == 1 ? 100 : 1000000;
        const auto value = [&]() -> T { return static_cast<T>(rng() % maximum + 1); };
        const T middle = static_cast<T>(sizeof(T) == 1 ? 50 : 500000), none = static_cast<T>(sizeof(T) == 1 ? 120 : 2000000);
        const auto test = [&](const std::string& what, auto std_run, auto our_run, bool sorted = false, bool twins = false) {
            const auto wrap = [&](auto& run) { return [&](bool prepare) {
                if (prepare) {
                    for (auto& x : in) x = value();
                    for (auto& x : sought) x = value();
                    for (auto& x : place) x = rng() % n;
                    if (sorted) for (std::size_t i = 0; i < many; ++i) std::sort(in.begin() + i * n, in.begin() + (i + 1) * n);
                    if (twins) for (std::size_t i = 1; i < in.size(); ++i) if (rng() & 1) in[i] = in[i - 1];
                    other = in;
                    work = in;
                    return;
                }
                for (std::size_t i = 0; i < many; ++i) run(i * n);
            }; };
            row(type + " " + what, n, static_cast<double>(many), wrap(std_run), wrap(our_run));
        };
        const auto at = [&](auto& v, std::size_t i) { return v.data() + i; };
#define BOTH(name, ...) \
        { const auto s = [&](std::size_t i) { namespace lib = std; __VA_ARGS__; }; \
          const auto o = [&](std::size_t i) { namespace lib = vibes; __VA_ARGS__; }; test(name, s, o SORTED); }
#define SORTED
        const vibes::less_than<T> low{middle};
        BOTH("find absent", keep(lib::find(at(in, i), at(in, i + n), none)))
        // Somewhere, so that how long to search can't be learnt.
        BOTH("find present", keep(lib::find(at(in, i), at(in, i + n), other[i + place[i / n]])))
        BOTH("find_if", keep(lib::find_if(at(in, i), at(in, i + n), vibes::less_than<T>{static_cast<T>(1)})))
        BOTH("count", keep(lib::count(at(in, i), at(in, i + n), middle)))
        BOTH("count_if", keep(lib::count_if(at(in, i), at(in, i + n), low)))
        BOTH("min_element", keep(lib::min_element(at(in, i), at(in, i + n))))
        BOTH("minmax_element", keep(lib::minmax_element(at(in, i), at(in, i + n))))
        BOTH("mismatch", keep(lib::mismatch(at(in, i), at(in, i + n), at(other, i))))
        BOTH("equal", keep(lib::equal(at(in, i), at(in, i + n), at(other, i))))
        BOTH("copy_if", keep(lib::copy_if(at(in, i), at(in, i + n), at(out, i), low)))
        BOTH("remove_if", keep(lib::remove_if(at(work, i), at(work, i + n), low)))
        BOTH("replace", lib::replace(at(work, i), at(work, i + n), middle, none))
        BOTH("reverse", lib::reverse(at(work, i), at(work, i + n)))
        BOTH("transform", lib::transform(at(in, i), at(in, i + n), at(other, i), at(out, i), std::plus<>()))
        BOTH("partition", keep(lib::partition(at(work, i), at(work, i + n), low)))
        BOTH("nth_element", lib::nth_element(at(work, i), at(work, i + n / 2), at(work, i + n)))
        BOTH("sort", lib::sort(at(work, i), at(work, i + n)))
#undef SORTED
#define SORTED , true
        // Sixteen searches of each array, as a single one would find nothing of it in the caches.
        BOTH("lower_bound", for (std::size_t j = 0; j < 16; ++j)
            keep(lib::lower_bound(at(in, i), at(in, i + n), sought[i / n * 16 + j])))
        BOTH("is_sorted", keep(lib::is_sorted(at(in, i), at(in, i + n))))
#undef SORTED
#define SORTED , false, true
        BOTH("unique", keep(lib::unique(at(work, i), at(work, i + n))))
#undef SORTED
#define SORTED
        // The sums below accumulate in T. Keep each signed prefix representable.
        if constexpr (std::is_integral_v<T> && std::is_signed_v<T>)
            maximum = std::min<std::uint64_t>(maximum, std::numeric_limits<T>::max() / n);
        if constexpr (std::is_integral_v<T>) BOTH("accumulate", keep(lib::accumulate(at(in, i), at(in, i + n), T{})))
        if constexpr (std::is_integral_v<T>) BOTH("partial_sum", keep(lib::partial_sum(at(in, i), at(in, i + n), at(out, i))))
    }
}

int main(int argc, char** argv) {
    if (argc > 1) only = argv[1];
    if (argc > 2) rounds = std::atoi(argv[2]);
    open_counter();
    std::puts("what,n,std_ns,vibes_ns,std_cycles,vibes_cycles");
    using i64 = std::int64_t;
    using str = std::string;
#if PART == 0 || PART == 1
    container<std::set<int>, vibes::set<int>>("set<int>", true);
    container<std::set<unsigned>, vibes::set<unsigned>>("set<unsigned>", true);
    container<std::set<double>, vibes::set<double>>("set<double>", true);
    container<std::map<i64, i64>, vibes::map<i64, i64>>("map<i64>", true);
    container<std::map<str, int>, vibes::map<str, int>>("map<string>", true);
    container<std::set<int>, vibes::fastset<int>>("fastset<int>", true);
    container<std::map<i64, i64>, vibes::fastmap<i64, i64>>("fastmap<i64>", true);
#endif
#if PART == 0 || PART == 2
    container<std::unordered_set<int>, vibes::unordered_set<int>>("unordered_set<int>", false);
    container<std::unordered_set<i64>, vibes::unordered_set<i64>>("unordered_set<i64>", false);
    container<std::unordered_map<int, int>, vibes::unordered_map<int, int>>("unordered_map<int>", false);
    container<std::unordered_map<i64, i64>, vibes::unordered_map<i64, i64>>("unordered_map<i64>", false);
    container<std::unordered_map<str, int>, vibes::unordered_map<str, int>>("unordered_map<string>", false);
#endif
#if PART == 0 || PART == 3
    algorithms<std::uint8_t>("u8");
    algorithms<int>("i32");
    algorithms<i64>("i64");
    algorithms<float>("f32");
    algorithms<double>("f64");
#endif
}
