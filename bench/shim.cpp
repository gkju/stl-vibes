// Times the shim's kernels against the standard templates they stand in for, on
// short ranges in particular. The minimum sizes in shim/include/vibes_shim come
// from here. Compile it the way existing software is compiled:
//
//   g++ -std=c++17 -O2 -isystem ../shim/include shim.cpp libvibes_shim.a -o shim
//
// Prints CSV. A kernel is called through the same probe as in the overload, but
// without the minimum size.
#include <algorithm>
#include <numeric>

#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <vector>

namespace {

using clock_type = std::chrono::steady_clock;
template<class T> using iter = typename std::vector<T>::iterator;

template<class T>
__attribute__((noinline)) void keep(T x) { asm volatile("" : : "g"(x) : "memory"); }

// Many different inputs of each size, so the branch predictor cannot learn one.
template<class T>
struct inputs {
    std::size_t n, count;
    std::vector<std::vector<T>> v;
};

template<class T>
inputs<T> make(std::size_t n, const char* pattern) {
    inputs<T> r{n, std::max<std::size_t>(1, std::min<std::size_t>(512, 262144 / n)), {}};
    std::mt19937_64 rng(n);
    for (std::size_t k = 0; k < r.count; ++k) {
        std::vector<T> v(n);
        for (std::size_t i = 0; i < n; ++i)
            v[i] = !std::strcmp(pattern, "random") ? static_cast<T>(rng() >> 33)
                 : !std::strcmp(pattern, "few") ? static_cast<T>(rng() % 4)
                 : !std::strcmp(pattern, "rare") ? static_cast<T>(i && rng() % 32 == 0 ? v[i - 1] : i + 2)
                 : !std::strcmp(pattern, "up") ? static_cast<T>(i) : static_cast<T>(n - i);
        r.v.push_back(std::move(v));
    }
    return r;
}

// Best nanoseconds per call over several rounds. 'f' gets a fresh copy.
template<class T, class F>
double time(const inputs<T>& in, bool copies, F f) {
    auto work = in.v;
    double best = 1e30;
    double spent = 0;
    for (int round = 0; round < 200 && (round < 5 || spent < 4e6); ++round) {
        if (copies) for (std::size_t k = 0; k < in.count; ++k) work[k].assign(in.v[k].begin(), in.v[k].end());
        const auto start = clock_type::now();
        for (auto& v : work) f(v);
        const double ns = std::chrono::duration<double, std::nano>(clock_type::now() - start).count();
        best = std::min(best, ns / static_cast<double>(in.count));
        spent += ns;
    }
    return best;
}

template<class T, class A, class B>
void row(const char* what, const char* type, const char* pattern, std::size_t n, bool copies, A standard, B kernel) {
    const auto in = make<T>(n, pattern);
    const double a = time(in, copies, standard), b = time(in, copies, kernel);
    std::printf("%s,%s,%s,%zu,%.2f,%.2f,%.2f\n", what, type, pattern, n, a, b, a / b);
}

template<class T>
void sorts(const char* type) {
    for (const char* pattern : {"random", "few", "up", "down"})
        for (std::size_t n : {32, 48, 64, 96, 128, 192, 256, 384, 512, 1024, 4096, 65536})
            row<T>("sort", type, pattern, n, true,
                   [](std::vector<T>& v) { std::sort<iter<T>>(v.begin(), v.end()); },
                   [](std::vector<T>& v) { vibes_shim::sort(v.data(), v.size(), false); });
}

template<class T>
void scans(const char* type) {
    namespace s = vibes_shim;
    using V = std::vector<T>;
    using I = iter<T>;
    const T none = static_cast<T>(-1);
    for (std::size_t n : {16, 32, 48, 64, 96, 128, 256, 1024, 16384}) {
        if (n * sizeof(T) < 64) continue;
        if (sizeof(T) != 1 && n >= 16 + 64 / sizeof(T)) {
            row<T>("find_miss", type, "random", n, false,
                   [=](V& v) { keep(std::find<I, T>(v.begin(), v.end(), none) - v.begin()); },
                   [=](V& v) { keep(s::find_index(v.data(), static_cast<std::ptrdiff_t>(v.size()), none)); });
            for (std::size_t at : {0, 6, 20}) {
                if (at >= n) continue;
                char name[32];
                std::snprintf(name, sizeof name, "find_at_%zu", at);
                row<T>(name, type, "up", n, false,
                       [=](V& v) { keep(std::find<I, T>(v.begin(), v.end(), static_cast<T>(at)) - v.begin()); },
                       [=](V& v) {
                           keep(s::find_index(v.data(), static_cast<std::ptrdiff_t>(v.size()), static_cast<T>(at)));
                       });
            }
        }
        if (n >= 17 + 64 / sizeof(T)) {
            // Every input is the same here, or the copies would not fit the cache.
            const V same = make<T>(n, "up").v[0];
            const T* other = same.data();
            row<T>("mismatch_same", type, "up", n, false,
                   [=](V& v) { keep(std::mismatch<I, const T*>(v.begin(), v.end(), other).first - v.begin()); },
                   [=](V& v) { keep(s::mismatch_index(v.data(), other, static_cast<std::ptrdiff_t>(v.size()))); });
            if (sizeof(T) > 1 || n < 128)
                row<T>("adjacent_find_miss", type, "up", n, false,
                       [](V& v) { keep(std::adjacent_find<I>(v.begin(), v.end()) - v.begin()); },
                       [](V& v) { keep(s::adjacent_index(v.data(), static_cast<std::ptrdiff_t>(v.size()))); });
        }
        row<T>("count", type, "few", n, false,
               [](V& v) { keep(std::count<I, T>(v.begin(), v.end(), T(1))); },
               [](V& v) { keep(s::count(v.data(), v.size(), T(1))); });
        for (const char* pattern : {"random", "up"})
            row<T>("min_element", type, pattern, n, false,
                   [](V& v) { keep(std::min_element<I>(v.begin(), v.end()) - v.begin()); },
                   [](V& v) { keep(s::min_element(v.data(), v.size())); });
        row<T>("minmax_element", type, "random", n, false,
               [](V& v) { keep(std::minmax_element<I>(v.begin(), v.end()).second - v.begin()); },
               [](V& v) { keep(s::min_element(v.data(), v.size()) + s::last_max_element(v.data(), v.size())); });
        row<T>("accumulate_int", type, "few", n, false,
               [](V& v) { keep(std::accumulate<I, int>(v.begin(), v.end(), 0)); },
               [](V& v) { keep(s::accumulate(v.data(), static_cast<std::ptrdiff_t>(v.size()), 0)); });
        row<T>("accumulate_long", type, "few", n, false,
               [](V& v) { keep(std::accumulate<I, long>(v.begin(), v.end(), 0L)); },
               [](V& v) { keep(s::accumulate(v.data(), static_cast<std::ptrdiff_t>(v.size()), 0L)); });
        for (const char* pattern : {"few", "rare", "up"}) {
            row<T>("remove", type, pattern, n, true,
                   [](V& v) { keep(std::remove<I, T>(v.begin(), v.end(), T(1)) - v.begin()); },
                   [](V& v) { keep(s::remove(v.data(), v.size(), T(1))); });
            row<T>("unique", type, pattern, n, true,
                   [](V& v) { keep(std::unique<I>(v.begin(), v.end()) - v.begin()); },
                   [](V& v) { keep(s::unique(v.data(), v.size())); });
            row<T>("replace", type, pattern, n, true,
                   [](V& v) { std::replace<I, T>(v.begin(), v.end(), T(1), T(2)); keep(v.data()); },
                   [](V& v) { s::replace(v.data(), v.size(), T(1), T(2)); keep(v.data()); });
        }
    }
}

} // namespace

int main(int argc, char** argv) {
    if (!vibes_shim::mode) return std::puts("the shim is off on this CPU"), 1;
    const char* part = argc > 1 ? argv[1] : "";
    std::puts("call,type,input,n,std_ns,kernel_ns,speedup");
    if (!*part || !std::strcmp(part, "sort")) {
        sorts<short>("i16");
        sorts<int>("i32");
        sorts<long>("i64");
        sorts<float>("f32");
        sorts<double>("f64");
    }
    if (!*part || !std::strcmp(part, "scan")) {
        scans<unsigned char>("u8");
        scans<short>("i16");
        scans<int>("i32");
        scans<long>("i64");
    }
}
