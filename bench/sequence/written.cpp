// Short calls on elements that the program has written one by one just before, as when it
// fills a small array. A wide load has to wait until all of those stores are done, and the
// plain loop does not. From this come the constants *_start in detail/simd.hpp (AVX-512)
// and detail/narrow_algorithms.hpp (AVX2). See "Elements written just before" in README.md.
//
//     written [,find,unique,] [8,12,16] [,u32,f64,]
//
// prints type,inputs,op,n,std,ours in ns per call, for all operations, sizes and types or
// those named, with commas around the names. The inputs are:
//     again    written just before, 512 arrays over and over, so std's branches are learned
//     new      written just before, 40,000 arrays, each once
//     old, old_new    the same two, but nothing is written before the call
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <string>
#include <type_traits>
#include <vector>

#include <vibes/algorithm.hpp>

namespace {

double now() {
    return std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now().time_since_epoch()).count();
}
template<class X>
[[gnu::always_inline]] inline void keep(const X& x) { asm volatile("" : : "r,m"(x) : "memory"); }

const char *only = "", *types = "";
std::vector<int> sizes{4, 6, 8, 12, 16, 20, 24, 28, 32, 40, 48, 64};
bool wanted(const char* names, const std::string& name) { return !*names || std::strstr(names, ("," + name + ",").c_str()); }

// Calls f(first, last, key, original) for each of the arrays. The distances between them and
// the places of the keys are random. With equal distances, arrays of one size would all start at
// the same few places in their cache lines, and a formula for the keys is learned by the
// processor, which makes std's binary searches look several times faster than they are.
struct arrays {
    std::vector<std::uint32_t> start, key;
    std::size_t end = 0;
    arrays(std::size_t count, int n, std::mt19937_64& random) {
        for (std::size_t i = 0; i < count; ++i) {
            start.push_back(static_cast<std::uint32_t>(end));
            key.push_back(static_cast<std::uint32_t>(random() % n));
            end += n + 8 + random() % 32;
        }
    }
};
template<bool Write, class T, class F>
[[gnu::noinline]] void loop(const T* from, T* copies, const arrays& all, int n, F f) {
    alignas(64) T room[64 / sizeof(T) + 8 + 1024];
    for (std::size_t i = 0; i < all.start.size(); ++i) {
        const T* p = from + all.start[i];
        T* q = Write ? room + 8 + all.start[i] % (64 / sizeof(T)) : copies + all.start[i];
        if constexpr (Write) {
            for (int j = 0; j < n; ++j) {
                q[j] = p[j];
                asm volatile("" : : : "memory"); // One store for each element.
            }
        }
        asm volatile("" : "+r"(q));
        f(q, q + n, p[all.key[i]], p);
    }
}

template<class T, class Std, class Ours>
void row(const char* type, const char* name, bool sorted, Std host, Ours ours) {
    if (!wanted(types, type) || !wanted(only, name)) return;
    for (const int n : sizes) for (const char* inputs : {"again", "new", "old", "old_new"}) {
        const bool write = inputs[0] != 'o', many = std::strstr(inputs, "new");
        std::mt19937_64 random(n);
        const arrays all(many ? 40000 : 512, n, random);
        std::vector<T> from(all.end);
        for (T& x : from) {
            if constexpr (std::is_floating_point_v<T>) x = static_cast<T>(random() >> 40);
            else x = static_cast<T>(random() >> (sizeof(T) == 1 ? 57 : 33)); // Leaves out the largest values.
        }
        if (sorted) for (const auto at : all.start) std::sort(from.begin() + at, from.begin() + at + n);
        std::vector<T> copies = from;

        const int repeats = many ? 1 : 30;
        const auto time = [&](auto f, double& best) {
            double sum = 0;
            for (int i = 0; i < repeats; ++i) {
                if (!write) copies = from; // As some calls move elements.
                const double begin = now();
                if (write) loop<true>(from.data(), copies.data(), all, n, f);
                else loop<false>(from.data(), copies.data(), all, n, f);
                sum += now() - begin;
            }
            best = std::min(best, sum / repeats / static_cast<double>(all.start.size()));
        };
        double best[2]{1e9, 1e9};
        for (int round = 0; round < 8; ++round) {
            time(host, best[0]);
            time(ours, best[1]);
        }
        std::printf("%s,%s,%s,%d,%.3f,%.3f\n", type, inputs, name, n, best[0], best[1]);
        std::fflush(stdout);
    }
}

#define ROW(name, sorted, call)                                                                                       \
    row<T>(type, name, sorted,                                                                                       \
           [=](T* a, T* b, [[maybe_unused]] T x, [[maybe_unused]] const T* same) { namespace lib = std; keep(lib::call); }, \
           [=](T* a, T* b, [[maybe_unused]] T x, [[maybe_unused]] const T* same) { namespace lib = vibes; keep(lib::call); });
template<class T>
void rows(const char* type) {
    static T out[1024];
    const T none = sizeof(T) == 1 ? T(200) : T(0xfffffff0u);
    static constexpr T half = std::is_floating_point_v<T> ? T(1 << 23) : sizeof(T) == 1 ? T(64) : T(1u << 30);
    const auto low = [](T x) { return x < half; };
    ROW("find", false, find(a, b, x))
    ROW("find_miss", false, find(a, b, none))
    ROW("count", false, count(a, b, x))
    ROW("mismatch", false, mismatch(a, b, same).first)
    ROW("equal", false, equal(a, b, same))
    ROW("lexicographical_compare", false, lexicographical_compare(a, b, same, same + (b - a)))
    ROW("adjacent_find", false, adjacent_find(a, b))
    ROW("is_sorted", true, is_sorted(a, b))
    ROW("min_element", false, min_element(a, b))
    ROW("minmax_element", false, minmax_element(a, b))
    ROW("lower_bound", true, lower_bound(a, b, x))
    ROW("equal_range", true, equal_range(a, b, x))
    ROW("remove_none", false, remove(a, b, none))
    ROW("remove_one", false, remove(a, b, x))
    ROW("remove_if", false, remove_if(a, b, low))
    ROW("unique", false, unique(a, b))
    ROW("copy_if", false, copy_if(a, b, out, low))
    ROW("remove_copy", false, remove_copy(a, b, out, x))
    ROW("unique_copy", false, unique_copy(a, b, out))
}

} // namespace

int main(int argc, char** argv) {
    if (argc > 1) only = argv[1];
    if (argc > 2) {
        sizes.clear();
        for (char* p = std::strtok(argv[2], ","); p; p = std::strtok(nullptr, ",")) sizes.push_back(std::clamp(std::atoi(p), 1, 1000));
    }
    if (argc > 3) types = argv[3];
    std::puts("type,inputs,op,n,std,ours");
    rows<std::uint32_t>("u32");
    rows<std::uint64_t>("u64");
    rows<float>("f32");
    rows<double>("f64");
    rows<std::uint8_t>("u8");
    rows<std::int16_t>("i16");
}
