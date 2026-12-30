#include <vibes/heap_sort.hpp>
#include <vibes/sort.hpp>

#include "check.hpp"
#include "deep.hpp"
#include "input.hpp"
#include "../nan.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <deque>
#include <functional>
#include <random>
#include <string>
#include <vector>

namespace {

constexpr bool constant_evaluation() {
    std::array<int, 40> a{};
    for (int i = 0; i < 40; ++i) a[i] = i * 7 % 40;
    vibes::heap_sort(a.begin(), a.end());
    for (int i = 0; i < 40; ++i) if (a[i] != i) return false;
    return true;
}
static_assert(constant_evaluation());

template<class T, class C>
void public_calls(C comp) {
    std::mt19937_64 rng(23);
    std::vector<std::size_t> sizes;
    for (std::size_t n = 0; n <= 1200; ++n) sizes.push_back(n);
    for (std::size_t n : {2047, 2048, 2049, 5000, 65536, 100'003, 1'000'033}) sizes.push_back(n);
    for (auto n : sizes) for (int p = 0; p < patterns; ++p) {
        const auto a = input<T>(n, p, rng);
        check(a, comp, [&](T* q, std::size_t m) { vibes::heap_sort(q, q + m, comp); }, rng());
    }
}

#if VIBES_SORT_AVX512
std::size_t fallback_calls = 0, fallback_keys = 0;
struct counted {
    template<class O>
    static void sort(typename O::key* keys, std::size_t n) {
        ++fallback_calls;
        fallback_keys += n;
        vibes::detail::sorting::careful_fallback<>::sort<O>(keys, n);
    }
};

// The worst pivots there are, the first or the last key. 'keys_read' adds up the
// ranges they were chosen for.
std::size_t keys_read = 0;
template<std::size_t HeapBytes>
struct hostile_pivots {
    static constexpr std::size_t heap_bytes = HeapBytes;
    template<class O>
    static typename O::key choose(const typename O::key* keys, std::size_t n, vibes::detail::sorting::random_bits& random) {
        keys_read += n;
        const auto [low, high] = vibes::detail::sorting::scan_bounds<O>(keys, n);
        return random() % 2 ? low : high;
    }
};

template<class T, bool Down, std::size_t HeapBytes>
void hostile(std::size_t n, int pattern, std::mt19937_64& rng) {
    using O = vibes::detail::sorting::order<T, Down>;
    keys_read = 0;
    check(input<T>(n, pattern, rng), O::before, [](T* q, std::size_t m) {
        vibes::detail::sorting::careful_fallback<hostile_pivots<HeapBytes>>::template sort<O>(q, m);
    }, rng());
    CHECK(keys_read <= n * static_cast<std::size_t>(std::bit_width(n)));
}

template<class T>
void as_fallback() {
    namespace sorting = vibes::detail::sorting;
    using O = sorting::order<T, false>;
    std::mt19937_64 rng(31);
    alignas(64) T buffer[sorting::buffer_size<T>];
    for (std::size_t n = sorting::base_size<T> + 1; n < 3000; n += 1 + rng() % 40) for (int depth = 0; depth < 4; ++depth)
        check(input<T>(n, static_cast<int>(rng() % patterns), rng), std::less<>{}, [&](T* q, std::size_t m) {
            sorting::random_bits random;
            sorting::quicksort<O>(q, m, depth, buffer, random);
        }, rng());
    // Small heaps leave more to the careful pivots.
    for (std::size_t n = sorting::base_size<T> + 1; n < 60'000; n += 1 + n / 8 + rng() % 40) for (int p = 0; p < patterns; ++p) {
        hostile<T, false, 4096>(n, p, rng);
        hostile<T, true, 4096>(n, p, rng);
    }
    for (int p = 0; p < patterns; ++p) hostile<T, false, sorting::sampled_pivots::heap_bytes>(1'500'007, p, rng);
    if constexpr (sizeof(T) >= 4) for (std::size_t n : {5000, 100'000, 1'000'000}) {
        fallback_calls = fallback_keys = 0;
        check(deep_input<T>(n, n), std::less<>{}, [](T* q, std::size_t m) { sorting::vector_sort<O, counted>(q, m); });
        CHECK(fallback_calls == 1 && fallback_keys > n / 2);
    }
}

template<class T>
void nan_loses_no_keys() {
    using O = vibes::detail::sorting::order<T, false>;
    std::mt19937_64 rng(3);
    const auto all = [&](std::size_t n) {
        check_with_nan<T>(n, rng, [](T* a, T* b) { vibes::heap_sort(a, b); });
        check_with_nan<T>(n, rng, [](T* a, T* b) { vibes::heap_sort(a, b, std::greater<>{}); });
        check_with_nan<T>(n, rng, [](T* a, T* b) {
            vibes::detail::sorting::careful_fallback<hostile_pivots<4096>>::template sort<O>(a, b - a);
        });
    };
    for (std::size_t n = 1; n < 1200; ++n) all(n);
    for (std::size_t n : {5000, 5001, 70'000}) for (int i = 0; i < 20; ++i) all(n);
}
#endif

template<class T>
void type_cases() {
    public_calls<T>(std::less<>{});
    public_calls<T>(std::greater<T>{});
#if VIBES_SORT_AVX512
    if constexpr (vibes::detail::sorting::can_compress<T>) as_fallback<T>();
    if constexpr (std::is_floating_point_v<T>) nan_loses_no_keys<T>();
#endif
}

void other_types() {
    std::deque<int> d{3, 1, 2};
    vibes::heap_sort(d.begin(), d.end());
    CHECK((d == std::deque<int>{1, 2, 3}));
    std::vector<std::string> s{"c", "a", "b"};
    vibes::heap_sort(s.begin(), s.end(), std::greater<>{});
    CHECK((s == std::vector<std::string>{"c", "b", "a"}));
    std::vector<int> a(1000);
    for (int i = 0; i < 1000; ++i) a[i] = i;
    vibes::heap_sort(a.begin(), a.end(), [](int x, int y) { return x % 10 < y % 10; });
    for (int i = 0; i < 1000; ++i) CHECK(a[i] % 10 == i / 100);
}

} // namespace

int main(int argc, char** argv) {
    const std::string only = argc > 1 ? argv[1] : "";
    const auto run = [&]<class T>(T, const char* type) { if (only.empty() || only == type) type_cases<T>(); };
    run(std::int16_t{}, "i16");
    run(std::uint16_t{}, "u16");
    run(std::int32_t{}, "i32");
    run(std::uint32_t{}, "u32");
    run(std::int64_t{}, "i64");
    run(std::uint64_t{}, "u64");
    run(float{}, "f32");
    run(double{}, "f64");
    if (only.empty() || only == "other") other_types();
}
