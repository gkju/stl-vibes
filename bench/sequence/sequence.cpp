#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include <benchmark/benchmark.h>

#include "loops.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <memory>
#include <numeric>
#include <random>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(__linux__)
#include <sched.h>
#endif

namespace {

// Check inside the timed program, before allocating the input buffers. The
// Linux launcher also sets memory policy on machines with multiple NUMA nodes.
bool check_placement() {
    const char* requested = std::getenv("VIBES_BENCH_CPU");
    if (!requested) return true;
    const auto cpu = std::stoul(requested);
#if defined(_WIN32)
    if (cpu >= sizeof(DWORD_PTR) * 8) return false;
    const auto mask = DWORD_PTR{1} << cpu;
    DWORD_PTR process_mask, system_mask;
    if (!SetProcessAffinityMask(GetCurrentProcess(), mask) ||
        !GetProcessAffinityMask(GetCurrentProcess(), &process_mask, &system_mask) ||
        process_mask != mask || GetCurrentProcessorNumber() != cpu) return false;
#elif defined(__linux__)
    cpu_set_t mask;
    if (cpu >= CPU_SETSIZE || sched_getaffinity(0, sizeof(mask), &mask) ||
        CPU_COUNT(&mask) != 1 || !CPU_ISSET(cpu, &mask) || sched_getcpu() != int(cpu))
        return false;
#else
    return false;
#endif
    benchmark::AddCustomContext("cpu", requested);
    return true;
}

enum class data_set { sorted_pairs, needles, split, wide, distinct_neighbors, normal, first, middle, half, sparse, dense, toggle, offset };

constexpr std::size_t alignment = 64;

// Keep real std::vector iterators. Each allocation has its own padding and
// must be aligned separately, including the second input and output.
template<class T>
auto buffer_start(std::vector<T>& buffer, bool offset) {
    const auto address = reinterpret_cast<std::uintptr_t>(buffer.data());
    const auto bytes = (alignment - address % alignment) % alignment;
    return buffer.begin() + bytes / sizeof(T) + offset;
}

template<class T>
void make_input(std::span<T> input, data_set data) {
    using enum data_set;
    std::minstd_rand rng(1979);
    if (data == distinct_neighbors) {
        std::iota(input.begin(), input.end(), T{0});
    } else if (data == wide) {
        for (auto& x : input) x = static_cast<T>(rng());
    } else {
        for (auto& x : input) x = static_cast<T>(1 + rng() % 127);
        if (data == first) input.front() = 0;
        if (data == middle) input[input.size() / 2] = 0;
        if (data == half || data == toggle || data == sparse || data == dense) {
            const unsigned percent = data == sparse ? 1 : data == dense ? 99 : 50;
            for (auto& x : input)
                if (rng() % 100 < percent) x = 0;
        }
    }
}

template<class T, class Operation>
void measure(benchmark::State& state, data_set data, Operation op) {
    const auto n = static_cast<std::size_t>(state.range(0));
    const auto capacity = n + alignment / sizeof(T);
    std::vector<T> input(capacity), other(capacity);
    // partition_copy needs two disjoint, independently aligned destinations.
    const bool two_outputs = data == data_set::split || data == data_set::sorted_pairs;
    std::vector<T> output(two_outputs ? 2 * capacity : capacity);
    const bool offset = data == data_set::offset;
    const auto a = buffer_start(input, offset);
    const auto b = buffer_start(other, offset);
    const auto out = buffer_start(output, offset);
    for (auto start : {a, b, out}) {
        const auto address = reinterpret_cast<std::uintptr_t>(std::to_address(start));
        if (address % alignment != (offset ? sizeof(T) : 0)) {
            state.SkipWithError("Wrong benchmark buffer alignment");
            return;
        }
    }
    if (data == data_set::sorted_pairs) {
        // Independent, strictly increasing keys with irregular overlap.
        std::minstd_rand rng(1979);
        T x = 0, y = 0;
        for (std::size_t i = 0; i < n; ++i) {
            a[i] = (x += static_cast<T>(1 + rng() % 3));
            b[i] = (y += static_cast<T>(1 + rng() % 3));
        }
    } else {
        make_input(std::span<T>(a, n), data);
        std::copy_n(a, n, b);
        if (data == data_set::needles)
            std::iota(b, b + 4, T{200}); // normal inputs are in [1, 127]
    }
    std::copy_n(a, n, out);
    const typename std::vector<T>::const_iterator first = a, second = b;
    const auto last = first + n;
    benchmark::DoNotOptimize(std::to_address(first));
    benchmark::DoNotOptimize(std::to_address(second));
    benchmark::DoNotOptimize(std::to_address(out));
    const auto run = [&] { return op(first, last, second, out); };
    for (auto _ : state) {
        benchmark::ClobberMemory();
        if constexpr (std::is_void_v<decltype(run())>) {
            run();
        } else {
            auto result = run();
            benchmark::DoNotOptimize(result);
        }
    }
    benchmark::ClobberMemory();
    auto visited = n;
    if (data == data_set::first) visited = 1;
    if (data == data_set::middle) visited = n / 2 + 1;
    if (data == data_set::toggle || data == data_set::sorted_pairs) visited = 2 * n;
    state.SetItemsProcessed(state.iterations() * visited);
}

template<class T, class Operation>
void add(const std::string& name, data_set data, Operation op) {
    benchmark::RegisterBenchmark(name.c_str(), &measure<T, Operation>, data, op)
        ->Arg(8)->Arg(64)->Arg(4096)->Arg(4099)->Arg(1048576)->UseRealTime();
}

template<class T>
void scans(const std::string& type, bool offset_sums) {
    using enum data_set;
    // The operation is a concrete lambda so the timed loop can inline each implementation.
#define ADD(lib, label, data, routine, ...) \
    add<T>(label "/" + type + "/" #lib, data, \
           [](auto a, auto b, [[maybe_unused]] auto c, [[maybe_unused]] auto out) { \
               return lib::routine(__VA_ARGS__); \
           })
#define RUN(...) ADD(std, __VA_ARGS__); ADD(vibes, __VA_ARGS__)
#define SCAN(...) RUN(__VA_ARGS__); ADD(loop, __VA_ARGS__)
    using Sum = std::conditional_t<(sizeof(T) < 4), std::uint32_t, T>;
    if (offset_sums) {
        SCAN("accumulate_offset", offset, accumulate, a, b, Sum{0});
        if constexpr (sizeof(T) == 4) {
            SCAN("accumulate_u64_offset", offset, accumulate, a, b, std::uint64_t{0});
        }
        return;
    }
    SCAN("search_n_miss", normal, search_n, a, b, 3, T{0});
    SCAN("find_first_of_miss", needles, find_first_of, a, b, c, c + 4);
    SCAN("find_miss", normal, find, a, b, T{0});
    SCAN("find_first", first, find, a, b, T{0});
    SCAN("find_middle", middle, find, a, b, T{0});
    SCAN("count_half", half, count, a, b, T{0});
    SCAN("mismatch_same", normal, mismatch, a, b, c);
    SCAN("equal_same", normal, equal, a, b, c);
    SCAN("accumulate", normal, accumulate, a, b, Sum{0});
    if constexpr (sizeof(T) >= 4) {
        SCAN("merge", sorted_pairs, merge, a, b, c, c + (b - a), out);
        SCAN("set_intersection", sorted_pairs, set_intersection, a, b, c, c + (b - a), out);
        SCAN("set_difference", sorted_pairs, set_difference, a, b, c, c + (b - a), out);
        SCAN("set_union", sorted_pairs, set_union, a, b, c, c + (b - a), out);
        SCAN("set_symmetric_difference", sorted_pairs, set_symmetric_difference, a, b, c, c + (b - a), out);
        SCAN("transform_scan_xor", wide, transform_inclusive_scan, a, b, out, std::bit_xor<>{}, std::bit_not<>{});
        SCAN("reduce_xor", wide, reduce, a, b, T{0}, std::bit_xor<>{});
        SCAN("is_sorted_until", distinct_neighbors, is_sorted_until, a, b);
        SCAN("replace_copy_if_half", normal, replace_copy_if, a, b, out, vibes::less_than{T{64}}, T{42});
        constexpr std::ptrdiff_t line = alignment / sizeof(T);
        SCAN("partition_copy_half", split, partition_copy, a, b, out,
             out + ((b - a + line - 1) / line) * line, vibes::less_than{T{64}});
        SCAN("iota", normal, iota, out, out + (b - a), T{9});
        SCAN("fill", normal, fill, out, out + (b - a), T{17});
        SCAN("transform_plus", normal, transform, a, b, c, out, std::plus<>{});
        SCAN("inner_product", normal, inner_product, a, b, c, T{0});
        SCAN("adjacent_difference", normal, adjacent_difference, a, b, out);
        SCAN("reverse_copy", normal, reverse_copy, a, b, out);
        SCAN("inclusive_scan", normal, inclusive_scan, a, b, out);
        SCAN("exclusive_scan", normal, exclusive_scan, a, b, out, T{0});
    }
    if constexpr (sizeof(T) == 4) {
        SCAN("inner_product_u64", wide, inner_product, a, b, c, std::uint64_t{0});
        SCAN("accumulate_u64", normal, accumulate, a, b, std::uint64_t{0});
        SCAN("unique_copy", half, unique_copy, a, b, out);
        // Two timed passes restore the same input without timing a fresh copy.
        add<T>("replace_pair/" + type + "/std", toggle, [](auto a, auto b, auto, auto out) {
            std::replace(out, out + (b - a), T{0}, T{200});
            benchmark::ClobberMemory();
            std::replace(out, out + (b - a), T{200}, T{0});
        });
        add<T>("replace_pair/" + type + "/vibes", toggle, [](auto a, auto b, auto, auto out) {
            vibes::replace(out, out + (b - a), T{0}, T{200});
            benchmark::ClobberMemory();
            vibes::replace(out, out + (b - a), T{200}, T{0});
        });
        SCAN("count_if_half", normal, count_if, a, b, vibes::less_than{T{64}});
        SCAN("adjacent_miss", distinct_neighbors, adjacent_find, a, b);
        SCAN("copy_if_half", normal, copy_if, a, b, out, vibes::less_than{T{64}});
        SCAN("min_element_wide", wide, min_element, a, b);
        SCAN("minmax_element_wide", wide, minmax_element, a, b);
        SCAN("min_element", normal, min_element, a, b);
        SCAN("max_element", normal, max_element, a, b);
        SCAN("minmax_element", normal, minmax_element, a, b);
        SCAN("remove_copy_1pct", sparse, remove_copy, a, b, out, T{0});
        SCAN("remove_copy_50pct", half, remove_copy, a, b, out, T{0});
        SCAN("remove_copy_99pct", dense, remove_copy, a, b, out, T{0});
        RUN("copy", normal, copy, a, b, out);
    }
}

template<class T>
void real_scans(const std::string& type) {
    SCAN("reduce", data_set::normal, reduce, a, b, T{0}, std::plus<>{});
    SCAN("transform_reduce", data_set::normal, transform_reduce, a, b, c, T{0});
#undef SCAN
#undef RUN
#undef ADD
}

// Reuse a single allocation across all repetitions. Rebuilding the largest
// input for every sample would touch more memory than the sum itself.
void sum_sweep(std::vector<std::uint32_t>& input) {
    using T = std::uint32_t;
    constexpr int per_kib = 1024 / sizeof(T);
    constexpr int largest_kib = 256 * 1024;
    input.resize(largest_kib * per_kib + alignment / sizeof(T));
    const auto start = buffer_start(input, false);
    std::iota(start, input.end(), T{0});
    const std::vector<T>::const_iterator first = start;
    auto add_sum = [first](const char* name, auto sum) {
        auto* test = benchmark::RegisterBenchmark(name, [first, sum](benchmark::State& state) {
            const auto n = state.range(0);
            const auto last = first + n;
            if (reinterpret_cast<std::uintptr_t>(std::to_address(first)) % alignment != 0) {
                state.SkipWithError("Wrong sum alignment");
                return;
            }
            // Warm this prefix and validate the modular result before timing.
            if (sum(first, last) != static_cast<T>(n * (n - 1) / 2)) {
                state.SkipWithError("Wrong sum");
                return;
            }
            for (auto _ : state) {
                benchmark::ClobberMemory();
                auto result = sum(first, last);
                benchmark::DoNotOptimize(result);
            }
            state.SetBytesProcessed(state.iterations() * n * sizeof(T));
        });
        for (int kib : {16, 32, 64, 256, 512, 1024, 2048, 4096, 16384, 49152, 65536, 131072, largest_kib})
            test->Arg(kib * per_kib);
        test->UseRealTime();
    };
    add_sum("accumulate/u32/std", [](auto a, auto b) { return std::accumulate(a, b, T{0}); });
    add_sum("accumulate/u32/loop", [](auto a, auto b) { return loop::accumulate(a, b, T{0}); });
    add_sum("accumulate/u32/vibes", [](auto a, auto b) { return vibes::accumulate(a, b, T{0}); });
}

} // namespace

int main(int argc, char** argv) {
    if (!check_placement()) {
        std::fputs("Could not verify requested CPU affinity\n", stderr);
        return 1;
    }
    benchmark::AddCustomContext("compiler", VIBES_BENCH_COMPILER);
    benchmark::AddCustomContext("arch", VIBES_BENCH_ARCH);
#if defined(__FAST_MATH__) || defined(_M_FP_FAST)
    benchmark::AddCustomContext("fast_math", "enabled");
#else
    benchmark::AddCustomContext("fast_math", "disabled");
#endif
    benchmark::AddCustomContext("vibes_avx512", VIBES_AVX512 ? "enabled" : "disabled");
    const char* selected = std::getenv("VIBES_BENCH_SUITE");
    const std::string suite = selected ? selected : "aligned";
    std::vector<std::uint32_t> sweep_input;
    if (suite == "sum-sweep") {
        benchmark::AddCustomContext("alignment", "64B");
        sum_sweep(sweep_input);
    } else if (suite == "aligned" || suite == "offset-sums") {
        const bool offset = suite == "offset-sums";
        benchmark::AddCustomContext("alignment", offset ? "64B+1element" : "64B");
        scans<std::uint8_t>("u8", offset);
        scans<std::uint16_t>("u16", offset);
        scans<std::uint32_t>("u32", offset);
        scans<std::uint64_t>("u64", offset);
        if (!offset) {
            real_scans<float>("f32");
            real_scans<double>("f64");
        }
    } else {
        std::fputs("Unknown benchmark suite\n", stderr);
        return 1;
    }
    benchmark::Initialize(&argc, argv);
    if (benchmark::ReportUnrecognizedArguments(argc, argv)) return 1;
    benchmark::RunSpecifiedBenchmarks();
    benchmark::Shutdown();
}
