#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include "check.hpp"

#include <array>
#include <deque>
#include <limits>
#include <numeric>
#include <random>
#include <vector>

constexpr bool compile_time() {
    std::array<int, 64> a{}, b{};
    vibes::iota(a.begin(), a.end(), 1);
    vibes::reverse(a.begin(), a.end());
    vibes::partial_sum(a.begin(), a.end(), b.begin());
    vibes::adjacent_difference(b.begin(), b.end(), b.begin());
    return a == b && vibes::reduce(a.begin(), a.end()) == 2080;
}
static_assert(compile_time());

template<class T>
void check() {
    std::mt19937 rng(147);
    for (int n = 0; n <= 300; ++n) {
        const int offset = 1 + n % 17;
        std::vector<T> input(n + offset + 2), second(input.size());
        for (auto& x : input) x = static_cast<T>(std::is_signed_v<T> ? rng() % 5 : rng());
        for (auto& x : second) x = static_cast<T>(rng() % 5);
        const auto first = input.cbegin() + offset, last = first + n, rhs = second.cbegin() + offset;
        const T init = std::is_signed_v<T> ? T{7} : std::numeric_limits<T>::max();
        CHECK(vibes::reduce(first, last, init) == std::reduce(first, last, init));
        CHECK(vibes::inner_product(first, last, rhs, init) == std::inner_product(first, last, rhs, init));
        CHECK(vibes::transform_reduce(first, last, rhs, init) == std::transform_reduce(first, last, rhs, init));
        auto a = input, b = input;
        auto x = a.begin() + offset, y = b.begin() + offset;
        CHECK(vibes::fill_n(x, -1, T{4}) == x);
        CHECK(a == b);
        CHECK(vibes::fill_n(x, n, T{4}) == x + n);
        std::fill_n(y, n, T{4});
        CHECK(a == b);
        vibes::iota(x, x + n, init);
        std::iota(y, y + n, init);
        CHECK(a == b);
        vibes::reverse(x, x + n);
        std::reverse(y, y + n);
        CHECK(a == b);
        CHECK(vibes::reverse_copy(first, last, x) == x + n);
        std::reverse_copy(first, last, y);
        CHECK(a == b);
        auto c = second, d = second;
        CHECK(vibes::swap_ranges(x, x + n, c.begin()) == c.begin() + n);
        std::swap_ranges(y, y + n, d.begin());
        CHECK(a == b && c == d);

        auto transform = [&](auto op) {
            CHECK(vibes::transform(first, last, rhs, x, op) == x + n);
            std::transform(first, last, rhs, y, op);
            CHECK(a == b);
            CHECK(vibes::transform(x, x + n, rhs, x, op) == x + n);
            std::transform(y, y + n, rhs, y, op);
            CHECK(a == b);
        };
        CHECK(vibes::transform(first, last, x, std::bit_not<>{}) == x + n);
        std::transform(first, last, y, std::bit_not<>{});
        CHECK(a == b);
        transform(std::plus<>{});
        transform(std::minus<T>{});
        transform(std::multiplies<>{});
        transform(std::bit_xor<T>{});
        transform(std::bit_and<>{});
        transform(std::bit_or<>{});
        transform([](T left, T right) { return left ^ right; });

        auto compare = [&](auto ours, auto ref) {
            std::copy(first, last, x);
            std::copy(first, last, y);
            CHECK(ours(x, x + n, x) == x + n);
            ref(y, y + n, y);
            CHECK(a == b);
            CHECK(ours(first, last, x) == x + n);
            ref(first, last, y);
            CHECK(a == b && a.front() == input.front() && a.back() == input.back());
        };
#define COMPARE(fn, ...) compare([&](auto... it) { return vibes::fn(it... __VA_OPT__(,) __VA_ARGS__); }, \
                                 [&](auto... it) { return std::fn(it... __VA_OPT__(,) __VA_ARGS__); })
        COMPARE(partial_sum);
        COMPARE(inclusive_scan);
        COMPARE(partial_sum, std::bit_and<>{});
        COMPARE(inclusive_scan, std::bit_or<T>{});
        COMPARE(inclusive_scan, std::bit_xor<>{}, init);
        COMPARE(transform_inclusive_scan, std::bit_and<>{}, std::bit_not<T>{});
        COMPARE(transform_inclusive_scan, std::plus<>{}, std::negate<T>{}, init);
        COMPARE(transform_exclusive_scan, init, std::bit_xor<T>{}, std::bit_not<>{});
        COMPARE(transform_exclusive_scan, init, std::plus<>{}, std::identity{});
        CHECK(vibes::transform_reduce(first, last, init, std::plus<>{}, std::negate<T>{}) ==
              std::transform_reduce(first, last, init, std::plus<>{}, std::negate<T>{}));
        CHECK(vibes::accumulate(first, last, init, std::bit_xor<>{}) ==
              std::accumulate(first, last, init, std::bit_xor<>{}));
        CHECK(vibes::reduce(first, last, init, std::bit_and<>{}) ==
              std::reduce(first, last, init, std::bit_and<>{}));
        COMPARE(inclusive_scan, std::plus<T>{}, init);
        COMPARE(exclusive_scan, init);
        COMPARE(exclusive_scan, init, std::bit_xor<>{});
        COMPARE(adjacent_difference);
        COMPARE(adjacent_difference, std::plus<>{});
#undef COMPARE
    }
}

template<class T>
void check_real() {
    std::vector<T> a(129);
    for (std::size_t n = 0; n < a.size(); ++n) {
        a[n] = static_cast<T>(n % 11);
        const auto first = a.begin(), last = first + n;
        CHECK(vibes::reduce(first, last, T{4}) == std::reduce(first, last, T{4}));
        CHECK(vibes::transform_reduce(first, last, first, T{3}) ==
              std::transform_reduce(first, last, first, T{3}));
    }
    a[0] = static_cast<T>(1e20);
    a[1] = -a[0];
    CHECK(vibes::accumulate(a.begin(), a.end(), T{}) == std::accumulate(a.begin(), a.end(), T{}));
    std::vector<T> ones(a.size(), T{1});
    CHECK(vibes::inner_product(a.begin(), a.end(), ones.begin(), T{}) ==
          std::inner_product(a.begin(), a.end(), ones.begin(), T{}));
}

int main() {
    check_real<float>();
    check_real<double>();
    check<std::uint8_t>();
    check<std::uint16_t>();
    check<std::uint32_t>();
    check<std::int32_t>();
    check<std::uint64_t>();
    check<std::int64_t>();
    std::deque<int> d{1, 2, 3};
    std::vector<long long> v;
    vibes::inclusive_scan(d.begin(), d.end(), std::back_inserter(v), std::plus<>{}, 10LL);
    CHECK((v == std::vector<long long>{11, 13, 16}));
    CHECK(vibes::transform_reduce(d.begin(), d.end(), 0, std::plus<>{}, [](int i) { return i * i; }) == 14);
    std::vector<std::uint32_t> high(65, 0xffffffffu);
    CHECK(vibes::inner_product(high.begin(), high.end(), high.begin(), 0ULL) == 65);
    CHECK(vibes::reduce(high.begin(), high.end(), 0ULL) == std::reduce(high.begin(), high.end(), 0ULL));
    std::vector<std::int32_t> neg(1007, -130), pos(1007, 17);
    CHECK(vibes::inner_product(neg.begin(), neg.end(), pos.begin(), 5LL) == 5LL - 130LL * 17 * 1007);
    CHECK(vibes::transform_reduce(neg.begin(), neg.end(), pos.begin(), 5LL) == 5LL - 130LL * 17 * 1007);
#if VIBES_AVX512  // Elsewhere it is the host's, which adds these products as ints.
    std::vector<std::int32_t> wide(4, 40000);
    CHECK(vibes::transform_reduce(wide.begin(), wide.end(), wide.begin(), 0LL) == 4LL * 40000 * 40000);
#endif
    auto x = high;
    vibes::partial_sum(high.begin(), high.end(), x.begin(), std::bit_xor<>{});
    CHECK(x[63] == 0 && x[64] == high[64]);
    vibes::sort(x.begin(), x.end());
    CHECK(vibes::is_sorted(x.begin(), x.end()));
}
