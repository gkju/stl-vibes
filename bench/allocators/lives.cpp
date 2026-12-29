// Whole lives of containers with different allocators, one container, allocator and
// size per process. Any malloc can be tested with LD_PRELOAD. run.py runs the matrix.
//
//   lives WHAT CONTAINER ALLOCATOR ELEMENTS
//
// With VIBES_NO_HUGE_PAGES set, Linux gives this process none, as if they were turned off.
//
// WHAT
//   sizes     the blocks that one container asks for, and how long it keeps them
//   large     one container: fill it, look up, look up with each key waiting for the
//             last result, erase and insert in turn, destroy
//   short     one small container at a time
//   many      2^21 elements in small containers of this size, all alive and filled in
//             turns, then destroyed in the order they were made
//   mixed     the same with sizes from 1 to twice ELEMENTS, and random ones replaced
//   handover  one thread fills small containers, another one destroys them
#include <vibes/allocators.hpp>
#include <vibes/distmap.hpp>
#include <vibes/fast_unordered.hpp>
#include <vibes/fastmap.hpp>
#include <vibes/map.hpp>
#include <vibes/unordered.hpp>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <string>
#include <string_view>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <thread>
#include <unistd.h>
#include <unordered_map>
#include <vector>

using u64 = std::uint64_t;
using element = std::pair<const u64, u64>;
using watch = std::chrono::steady_clock;

static double since(watch::time_point t) { return std::chrono::duration<double, std::nano>(watch::now() - t).count(); }
static u64 mix(u64 i) {
    i = (i + 1) * 0x9e3779b97f4a7c15u;
    i = (i ^ i >> 30) * 0xbf58476d1ce4e5b9u;
    i = (i ^ i >> 27) * 0x94d049bb133111ebu;
    return i ^ i >> 31;
}
static long faults() {
    rusage r;
    getrusage(RUSAGE_SELF, &r);
    return r.ru_minflt;
}
static double resident() { // MB in use now.
    long all = 0, here = 0;
    if (std::FILE* f = std::fopen("/proc/self/statm", "r")) {
        if (std::fscanf(f, "%ld %ld", &all, &here) != 2) here = 0;
        std::fclose(f);
    }
    return static_cast<double>(here) * static_cast<double>(sysconf(_SC_PAGESIZE)) / 1048576;
}
static volatile u64 sink;

static const char *what_, *container_, *allocator_;
static std::size_t n;
static void say(const char* metric, double value) { std::printf("%s,%s,%s,%zu,%s,%.4g\n", what_, container_, allocator_, n, metric, value); }

// Counts what a container asks for.
struct asked {
    std::map<std::size_t, std::pair<std::size_t, std::size_t>> by_size; // Allocated, and freed while the container lives.
    std::size_t now = 0, most = 0;
    bool ending = false;
};
static asked log_;
template<class T>
struct counting {
    using value_type = T;
    counting() = default;
    template<class U> counting(const counting<U>&) noexcept {}
    T* allocate(std::size_t k) {
        const std::size_t bytes = k * sizeof(T);
        ++log_.by_size[bytes].first;
        log_.most = std::max(log_.most, log_.now += bytes);
        return std::allocator<T>().allocate(k);
    }
    void deallocate(T* p, std::size_t k) noexcept {
        log_.now -= k * sizeof(T);
        if (!log_.ending) ++log_.by_size[k * sizeof(T)].second;
        std::allocator<T>().deallocate(p, k);
    }
    friend bool operator==(const counting&, const counting&) { return true; }
};
namespace vibes::detail { template<class T> inline constexpr bool std_allocator<counting<T>> = true; }

template<class M>
static void sizes() {
    {
        M m;
        for (std::size_t i = 0; i < n; ++i) m.insert(element(mix(i), i));
        log_.ending = true;
    }
    for (const auto& [bytes, times] : log_.by_size) std::printf("%s,%s,%zu bytes,%zu asked,%zu freed before the end\n", container_, allocator_, bytes, times.first, times.second);
    say("most bytes", static_cast<double>(log_.most));
}

template<class M>
static void large() {
    const std::size_t q = std::min<std::size_t>(n, 2'000'000);
    const double before = resident();
    long f = faults();
    u64 s = 0;
    auto t = watch::now();
    {
        M m;
        for (std::size_t i = 0; i < n; ++i) m.insert(element(mix(i), i));
        say("fill", since(t) / static_cast<double>(n));
        say("faults", static_cast<double>(faults() - f));
        say("MB", resident() - before);
        t = watch::now();
        for (std::size_t i = 0; i < q; ++i) s += m.find(mix(mix(i) % n))->second;
        say("find", since(t) / static_cast<double>(q));
        t = watch::now();
        u64 x = 0;
        for (std::size_t i = 0; i < q; ++i) x = m.find(mix((mix(i) ^ x) % n))->second;
        say("find in a chain", since(t) / static_cast<double>(q));
        t = watch::now();
        for (std::size_t i = 0; i < q; ++i) {
            m.erase(mix(i));
            m.insert(element(mix(n + i), i));
        }
        say("change", since(t) / static_cast<double>(q));
        s += x;
        t = watch::now();
    }
    say("destroy", since(t) / static_cast<double>(n));
    say("MB kept", resident() - before);
    sink = s;
}

template<class M>
static void fill(M& m, u64 from, std::size_t size) {
    for (std::size_t j = 0; j < size; ++j) m.insert(element(mix(from + j), j));
}

template<class M>
static void brief() {
    const std::size_t rounds = 4'000'000 / n + 1;
    u64 s = 0;
    double best = 1e99;
    for (int r = 0; r < 3; ++r) {
        const auto t = watch::now();
        for (std::size_t i = 0; i < rounds; ++i) {
            M m;
            fill(m, i * 7, n);
            s += m.size();
        }
        best = std::min(best, since(t) / static_cast<double>(rounds));
    }
    say("life", best);
    sink = s;
}

template<class M>
static void many() {
    const std::size_t count = (std::size_t{1} << 21) / n;
    double filling = 1e99, finding = 1e99, ending = 1e99;
    u64 s = 0;
    for (int r = 0; r < 3; ++r) {
        std::vector<M> v(count);
        const double before = resident();
        const long f = faults();
        auto t = watch::now();
        for (std::size_t j = 0; j < n; ++j) for (std::size_t i = 0; i < count; ++i) v[i].insert(element(mix(i * 7 + j), j));
        filling = std::min(filling, since(t) / static_cast<double>(count * n));
        if (!r) say("faults", static_cast<double>(faults() - f)), say("MB", resident() - before);
        t = watch::now();
        for (std::size_t q = 0; q < 2'000'000; ++q) {
            const std::size_t i = mix(q) % count;
            s += v[i].find(mix(i * 7 + q % n))->second;
        }
        finding = std::min(finding, since(t) / 2e6);
        t = watch::now();
        v.clear();
        ending = std::min(ending, since(t) / static_cast<double>(count));
    }
    say("fill", filling);
    say("find", finding);
    say("destroy", ending);
    sink = s;
}

template<class M>
static void mixed() {
    const std::size_t count = (std::size_t{1} << 21) / n;
    std::vector<M> v(count);
    const double before = resident();
    const auto size = [](u64 i) { return 1 + mix(i) % (2 * n); };
    for (std::size_t i = 0; i < count; ++i) fill(v[i], i * 7, size(i));
    say("MB", resident() - before);
    const auto t = watch::now();
    const std::size_t rounds = 3 * count;
    for (std::size_t i = 0; i < rounds; ++i) {
        M& m = v[mix(~i) % count];
        m = M();
        fill(m, i * 7, size(count + i));
    }
    say("replace", since(t) / static_cast<double>(rounds));
    say("MB later", resident() - before);
}

template<class M>
static void handover() {
    constexpr std::size_t batch = 1024;
    const std::size_t batches = 4'000'000 / n / batch + 1;
    std::atomic<std::vector<M>*> slot = nullptr;
    const auto t = watch::now();
    std::thread ends([&] {
        for (std::size_t b = 0; b < batches; ++b) {
            std::vector<M>* got;
            while (!(got = slot.exchange(nullptr, std::memory_order_acquire))) std::this_thread::yield();
            delete got;
        }
    });
    for (std::size_t b = 0; b < batches; ++b) {
        auto* v = new std::vector<M>(batch);
        for (std::size_t i = 0; i < batch; ++i) fill((*v)[i], (b * batch + i) * 7, n);
        while (slot.load(std::memory_order_relaxed)) std::this_thread::yield();
        slot.store(v, std::memory_order_release);
    }
    ends.join();
    say("life", since(t) / static_cast<double>(batches * batch));
    say("MB", resident());
}

template<class M>
static int run() {
    const std::string_view w = what_;
    if (w == "large") large<M>();
    else if (w == "short") brief<M>();
    else if (w == "many") many<M>();
    else if (w == "mixed") mixed<M>();
    else if (w == "handover") handover<M>();
    else if (w == "sizes") sizes<M>();
    else return 1;
    return 0;
}
template<class A>
static int with() {
    using less = std::less<u64>;
    using hash = std::hash<u64>;
    using equal = std::equal_to<u64>;
    const std::string_view c = container_;
    if (c == "std::map") return run<std::map<u64, u64, less, A>>();
    if (c == "std::unordered_map") return run<std::unordered_map<u64, u64, hash, equal, A>>();
    if (c == "map") return run<vibes::map<u64, u64, less, A>>();
    if (c == "fastmap") return run<vibes::fastmap<u64, u64, less, A>>();
    if (c == "distmap") return run<vibes::distmap<u64, u64, vibes::dist::uniform<>, less, A>>();
    if (c == "unordered_map") return run<vibes::unordered_map<u64, u64, hash, equal, A>>();
    if (c == "fast_unordered_map") return run<vibes::fast_unordered_map<u64, u64, hash, equal, A>>();
    return 1;
}
int main(int argc, char** argv) {
    if (argc != 5) return std::fputs("lives WHAT CONTAINER ALLOCATOR ELEMENTS\n", stderr), 1;
    what_ = argv[1], container_ = argv[2], allocator_ = argv[3], n = std::strtoull(argv[4], nullptr, 10);
    if (!n) return 1;
    if (std::getenv("VIBES_NO_HUGE_PAGES") && prctl(PR_SET_THP_DISABLE, 1, 0, 0, 0)) return 1;
    const std::string_view a = allocator_;
    if (std::string_view(what_) == "sizes") return with<counting<element>>();
    if (a == "pool") return with<vibes::pool_allocator<element>>();
    if (a == "huge") return with<vibes::huge_allocator<element>>();
    return with<std::allocator<element>>(); // With the malloc that run.py loaded.
}
