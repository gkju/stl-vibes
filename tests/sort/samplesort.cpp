#include <vibes/parallel_sort.hpp>
#include <vibes/samplesort.hpp>

#include "check.hpp"
#include "input.hpp"
#include "../nan.hpp"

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

template<class T, class C>
void public_calls(C comp) {
    std::mt19937_64 rng(5);
    for (std::size_t n : {0, 1, 2, 100, 5000, 300'007, emulated ? 1'000 : 3'000'017}) for (int p = 0; p < patterns; ++p) {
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
void nan_loses_no_keys() {
    using namespace vibes::detail::sorting;
    std::mt19937_64 rng(3);
    for (int i = 0; i < 8; ++i) {
        const std::size_t n = emulated ? 200'000 : 2'000'000 + i;
        check_with_nan<T>(n, rng, [](T* a, T* b) { vibes::samplesort(a, b); });
        check_with_nan<T>(n, rng, [](T* a, T* b) { vibes::parallel_sort(a, b, std::greater<>{}, 4); });
    }
    // Teams also split short inputs.
    for (std::size_t n = 1; n < 100 * block<T>; n += 1 + rng() % (5 * block<T>))
        check_with_nan<T>(n, rng, [](T* a, T* b) {
            CHECK(std::make_unique<team_sort<order<T, false>, 64>>(a, b - a)->sort(3));
        });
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
    if constexpr (std::is_floating_point_v<T>) nan_loses_no_keys<T>();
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
