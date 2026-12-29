// Compiled for the baseline CPU, because it runs before the CPU is checked.
#include "kernels.hpp"

#include <cpuid.h>

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace vibes_shim __attribute__((visibility("hidden"))) {

int mode = 0;

namespace {

constexpr auto calls = static_cast<std::size_t>(call::size);
constexpr const char* names[calls] = {
    "sort", "find", "count", "mismatch", "adjacent_find", "min_element", "max_element",
    "remove", "remove_copy", "unique", "unique_copy", "replace", "accumulate"};
std::atomic<unsigned long long> number[calls], elements[calls];

void print_calls() {
    bool any = false;
    for (const auto& n : number) any |= n.load() != 0;
    std::fputs(any ? "vibes shim: calls that reached a kernel\n" : "vibes shim: no call reached a kernel\n", stderr);
    for (std::size_t i = 0; i < calls; ++i)
        if (const auto n = number[i].load())
            std::fprintf(stderr, "%14s %12llu calls %15llu elements\n", names[i], n, elements[i].load());
}

// The features the kernels are compiled for, see CMakeLists.txt.
bool supported() {
    unsigned a, b, c, d; // Clang 18 can't be asked for lzcnt by name.
    const bool lzcnt = __get_cpuid(0x80000001, &a, &b, &c, &d) && (c >> 5 & 1);
    __builtin_cpu_init();
    return __builtin_cpu_supports("avx512f") && __builtin_cpu_supports("avx512bw") &&
           __builtin_cpu_supports("avx512cd") && __builtin_cpu_supports("avx512dq") &&
           __builtin_cpu_supports("avx512vl") && __builtin_cpu_supports("avx512vbmi2") &&
           __builtin_cpu_supports("avx2") && __builtin_cpu_supports("fma") &&
           __builtin_cpu_supports("bmi") && __builtin_cpu_supports("bmi2") &&
           lzcnt && __builtin_cpu_supports("popcnt");
}

__attribute__((constructor)) void start() {
    const char* wanted = std::getenv("VIBES_SHIM");
    if ((wanted && !std::strcmp(wanted, "off")) || !supported()) return;
    mode = 1;
    if (wanted && !std::strcmp(wanted, "stats")) {
        mode = 2;
        std::atexit(print_calls);
    }
}

} // namespace

void add_call(call c, std::size_t n) {
    number[static_cast<std::size_t>(c)].fetch_add(1, std::memory_order_relaxed);
    elements[static_cast<std::size_t>(c)].fetch_add(n, std::memory_order_relaxed);
}

} // namespace vibes_shim
