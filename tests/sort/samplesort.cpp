#include <vibes/parallel_sort.hpp>
#include <vibes/samplesort.hpp>

#include "check.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <functional>
#include <limits>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr bool constant_evaluation() {
    std::array<int, 40> a{};
    for (int i = 0; i < 40; ++i) a[i] = i * 7 % 40;
    vibes::samplesort(a.begin(), a.end());
    for (int i = 0; i < 40; ++i) if (a[i] != i) return false;
    return true;
}
static_assert(constant_evaluation());

constexpr int patterns = 11;

template<class T>
std::vector<T> input(std::size_t n, int pattern, std::mt19937_64& rng) {
    using lim = std::numeric_limits<T>;
    const auto any = [&] {
        if constexpr (std::is_floating_point_v<T>) return static_cast<T>(static_cast<std::int64_t>(rng())) / T(1e9);
        else return static_cast<T>(rng());
    };
    const T low = lim::has_infinity ? -lim::infinity() : lim::lowest(), high = lim::has_infinity ? lim::infinity() : lim::max();
    std::vector<T> a(n);
    for (std::size_t i = 0; i < n; ++i) {
        switch (pattern) {
        case 0: a[i] = any(); break;
        case 1: a[i] = static_cast<T>(i); break;
        case 2: a[i] = static_cast<T>(n - i); break;
        case 3: a[i] = high; break;
        case 4: a[i] = low; break;
        case 5: a[i] = rng() % 2 ? low : high; break;
        case 6: a[i] = static_cast<T>(rng() % 300); break;
        case 7: a[i] = rng() % 3 ? T(42) : any(); break;
        case 8: a[i] = static_cast<T>(rng() % 1000 ? i % 1000 : 7); break;
        // Most keys in a narrow range that a sample barely splits.
        case 9: a[i] = rng() % 1000 ? static_cast<T>(rng() % 100000) : any(); break;
        case 10: a[i] = rng() % 4 ? T(0) : std::is_floating_point_v<T> ? -T(0) : T(1); break;
        }
    }
    return a;
}

// The same multiset of bit patterns, so 0.0 and -0.0 both survive.
template<class T>
std::uint64_t fingerprint(const T* a, std::size_t n) {
    std::uint64_t sum = 0;
    for (std::size_t i = 0; i < n; ++i) {
        std::uint64_t x;
        if constexpr (sizeof(T) == 8) x = std::bit_cast<std::uint64_t>(a[i]);
        else if constexpr (sizeof(T) == 4) x = std::bit_cast<std::uint32_t>(a[i]);
        else x = static_cast<std::uint64_t>(a[i]);
        x = (x + 0x9e3779b97f4a7c15) * 0xbf58476d1ce4e5b9;
        sum += (x ^ x >> 31) * 0x94d049bb133111eb;
    }
    return sum;
}

// Sort with guard keys on both sides, at any offset from a cache line.
template<class T, class C, class F>
void check(const std::vector<T>& before, C comp, F sort) {
    const auto n = before.size(), offset = 16 + n % 16;
    std::vector<T> a(offset + n + 32, T(77));
    std::copy(before.begin(), before.end(), a.begin() + offset);
    sort(a.data() + offset, n);
    CHECK(std::is_sorted(a.begin() + offset, a.begin() + offset + n, comp));
    CHECK(fingerprint(a.data() + offset, n) == fingerprint(before.data(), n));
    for (std::size_t i = 0; i < a.size(); ++i) if (i < offset || i >= offset + n) CHECK(a[i] == T(77));
}

template<class T, class C>
void public_calls(C comp) {
    std::mt19937_64 rng(5);
    for (std::size_t n : {0, 1, 2, 100, 5000, 300'007, 3'000'017}) for (int p = 0; p < patterns; ++p) {
        const auto a = input<T>(n, p, rng);
        check(a, comp, [&](T* q, std::size_t m) { vibes::samplesort(q, q + m, comp); });
        check(a, comp, [&](T* q, std::size_t m) { vibes::parallel_sort(q, q + m, comp, 1 + p % 9); });
    }
}

#if VIBES_SORT_AVX512
template<class O, class T = typename O::key>
void splits_of_every_size() {
    using namespace vibes::detail::sorting;
    std::mt19937_64 rng(17);
    const auto comp = [](T a, T b) { return O::before(a, b); };
    const auto work = std::make_unique<workspace<T>>();
    CHECK(work->memory);
    for (int log = 1; log <= max_log_buckets; ++log)
        for (std::size_t n = 1; n < 60 * block<T>; n += n < 40 ? 1 : 1 + rng() % (6 * block<T>)) {
            // Whole blocks take the paths without an overflow block.
            if (rng() % 4 == 0) n = round_up(n, block<T>);
            for (int p = 0; p < patterns; ++p) {
                check(input<T>(n, p, rng), comp, [&](T* keys, std::size_t) {
                    classifier<O> c;
                    layout at;
                    split<O>(keys, n, log, c, at, *work);
                    CHECK(at.begin[c.buckets()] == n);
                    for (std::size_t i = 0; i < c.buckets(); ++i) {
                        complete<T>(keys, n, at, i, spill<T>(keys, n, at, i, work->overflow), work->overflow, &work, 1);
                        const auto first = keys + at.begin[i], last = keys + at.begin[i + 1];
                        if (c.finished(i)) CHECK(std::adjacent_find(first, last, std::not_equal_to<>{}) == last);
                        std::sort(first, last, comp);
                    }
                });
            }
        }
}

template<class O, class T = typename O::key>
void small_teams() {
    using namespace vibes::detail::sorting;
    std::mt19937_64 rng(23);
    const auto comp = [](T a, T b) { return O::before(a, b); };
    for (std::size_t threads : {1, 2, 3, 5, 8, 13})
        for (std::size_t n = 1; n < 100 * block<T>; n += 1 + rng() % (20 * block<T>))
            for (int p = 0; p < patterns; ++p)
                check(input<T>(n, p, rng), comp, [&](T* keys, std::size_t) {
                    CHECK(std::make_unique<team_sort<O, 64>>(keys, n)->sort(threads));
                });
}

template<class T>
void nan_stays_in_bounds() {
    std::mt19937_64 rng(3);
    auto a = input<T>(2'000'000, 6, rng);
    for (auto& x : a) if (rng() % 3 == 0) x = std::numeric_limits<T>::quiet_NaN();
    a.insert(a.begin(), 16, T(77));
    a.insert(a.end(), 16, T(77));
    for (std::size_t threads : {0, 1, 4}) {
        auto b = a;
        if (threads) vibes::parallel_sort(b.data() + 16, b.data() + b.size() - 16, std::less<>{}, threads);
        else vibes::samplesort(b.data() + 16, b.data() + b.size() - 16);
        for (std::size_t i = 0; i < 16; ++i) CHECK(b[i] == T(77) && b[b.size() - 1 - i] == T(77));
    }
}
#endif

template<class T>
void type_cases() {
    public_calls<T>(std::less<>{});
    public_calls<T>(std::greater<>{});
#if VIBES_SORT_AVX512
    splits_of_every_size<vibes::detail::sorting::order<T, false>>();
    splits_of_every_size<vibes::detail::sorting::order<T, true>>();
    small_teams<vibes::detail::sorting::order<T, false>>();
    small_teams<vibes::detail::sorting::order<T, true>>();
    if constexpr (std::is_floating_point_v<T>) nan_stays_in_bounds<T>();
#endif
}

void fallback_cases() {
    std::mt19937_64 rng(1);
    public_calls<std::uint16_t>(std::less<>{});
    std::vector<std::string> s{"c", "a", "b"};
    vibes::samplesort(s.begin(), s.end());
    CHECK(s.front() == "a");
    vibes::parallel_sort(s.begin(), s.end(), std::greater<>{});
    CHECK(s.front() == "c");
    auto v = input<int>(3'000'000, 0, rng);
    vibes::parallel_sort(v.begin(), v.end());
    CHECK(std::is_sorted(v.begin(), v.end()));
}

} // namespace

// With an argument, only the cases of one type run.
int main(int argc, char** argv) {
    const std::string only = argc > 1 ? argv[1] : "";
    if (only.empty() || only == "i32") type_cases<std::int32_t>();
    if (only.empty() || only == "u32") type_cases<std::uint32_t>();
    if (only.empty() || only == "i64") type_cases<std::int64_t>();
    if (only.empty() || only == "u64") type_cases<std::uint64_t>();
    if (only.empty() || only == "f32") type_cases<float>();
    if (only.empty() || only == "f64") type_cases<double>();
    if (only.empty() || only == "fallback") fallback_cases();
}
