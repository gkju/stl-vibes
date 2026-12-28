#include <vibes/algorithm.hpp>
#include "check.hpp"

#include <array>
#include <cmath>
#include <limits>
#include <numeric>
#include <vector>

template<class T>
void check() {
    constexpr T nan = std::numeric_limits<T>::quiet_NaN();
    constexpr T inf = std::numeric_limits<T>::infinity();
    constexpr std::array values{T{1}, T{-1}, -T{0}, T{0}, nan, T{5}, T{-2}, inf, -inf, nan};
    const auto same = [](T a, T b) {
        return (std::isnan(a) && std::isnan(b)) || (a == b && std::signbit(a) == std::signbit(b));
    };
    for (int n = 0; n < 180; ++n) {
        std::vector<T> input(n + 1), out(n + 2, T{9}), expected(out);
        auto a = input.begin() + 1, b = input.end();
        for (int i = 0; i < n; ++i) a[i] = values[(i + n) % values.size()];
        auto x = out.begin() + 1, y = expected.begin() + 1;
        CHECK(vibes::adjacent_find(a, b) == std::adjacent_find(a, b));
        CHECK(vibes::equal(a, b, a) == std::equal(a, b, a));
        CHECK(vibes::mismatch(a, b, a) == std::mismatch(a, b, a));
        for (T key : values) {
            const auto pred = vibes::less_than{key};
            CHECK(vibes::find(a, b, key) == std::find(a, b, key));
            CHECK(vibes::ranges::count(a, b, key) == std::count(a, b, key));
            CHECK(vibes::find_if(a, b, pred) == std::find_if(a, b, pred));
            CHECK(vibes::count_if(a, b, pred) == std::count_if(a, b, pred));
            CHECK(vibes::search_n(a, b, 2, key) == std::search_n(a, b, 2, key));
            auto i = vibes::copy_if(a, b, x, pred);
            auto j = std::copy_if(a, b, y, pred);
            CHECK(i - x == j - y && std::equal(out.begin(), out.end(), expected.begin(), same));
            CHECK(vibes::replace_copy(a, b, x, key, -T{0}) == x + n);
            std::replace_copy(a, b, y, key, -T{0});
            CHECK(std::equal(out.begin(), out.end(), expected.begin(), same));
        }
        CHECK(vibes::transform(a, b, x, std::negate<>{}) == x + n);
        std::transform(a, b, y, std::negate<>{});
        CHECK(std::equal(out.begin(), out.end(), expected.begin(), same));
        const auto binary = [&](auto op) {
            CHECK(vibes::transform(a, b, a, x, op) == x + n);
            std::transform(a, b, a, y, op);
            CHECK(std::equal(out.begin(), out.end(), expected.begin(), same));
        };
        binary(std::plus<>{});
        binary(std::minus<T>{});
        binary(std::multiplies<>{});
        std::iota(a, b, T{0});
        if (n >= 2) a[0] = -T{0};
        CHECK(vibes::is_sorted(a, b));
        CHECK(vibes::equal(a, b, a));
        CHECK(vibes::find(a, b, T{0}) == a);
        auto copy = input;
        if (n) copy[1] = T{0};
        CHECK(vibes::equal(a, b, copy.begin() + 1));
        vibes::fill(a, b, -T{0});
        CHECK(std::all_of(a, b, [](T v) { return std::signbit(v); }));
    }
}

int main() {
    check<float>();
    check<double>();
}
