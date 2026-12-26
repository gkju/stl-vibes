#include "../bench/loops.hpp"
#include "check.hpp"

#include <cstdint>
#include <numeric>
#include <random>
#include <vector>

namespace {

template<class T>
void check_loops() {
    std::minstd_rand rng(1979);
    for (int n : {0, 1, 2, 15, 16, 17, 63, 64, 65, 4099}) {
        std::vector<T> input(n);
        for (auto& x : input) x = static_cast<T>(rng() % 7);
        auto other = input;
        const auto a = input.cbegin(), b = input.cend(), c = other.cbegin();
        const auto pred = [](T x) { return x < 3; };
        CHECK(loop::find(a, b, T{0}) == std::find(a, b, T{0}));
        CHECK(loop::find(a, b, T{8}) == b);
        CHECK(loop::count(a, b, T{0}) == std::count(a, b, T{0}));
        CHECK(loop::count_if(a, b, pred) == std::count_if(a, b, pred));
        if constexpr (sizeof(T) <= 4)
            CHECK(loop::accumulate(a, b, 7u) == std::accumulate(a, b, 7u));
        CHECK(loop::accumulate(a, b, 7ull) == std::accumulate(a, b, 7ull));
        CHECK(loop::equal(a, b, c));
        CHECK(loop::mismatch(a, b, c) == std::mismatch(a, b, c));
        if (n) {
            ++other[n / 2];
            CHECK(!loop::equal(a, b, c));
            CHECK(loop::mismatch(a, b, c) == std::mismatch(a, b, c));
        }
        CHECK(loop::adjacent_find(a, b) == std::adjacent_find(a, b));
        CHECK(loop::min_element(a, b) == std::min_element(a, b));
        CHECK(loop::max_element(a, b) == std::max_element(a, b));
        CHECK(loop::minmax_element(a, b) == std::minmax_element(a, b));

        const auto check_output = [a, b, n](auto actual, auto expected, auto... args) {
            std::vector<T> x(n, T{99}), y = x;
            auto end_x = actual(a, b, x.begin(), args...);
            auto end_y = expected(a, b, y.begin(), args...);
            CHECK(end_x - x.begin() == end_y - y.begin());
            CHECK(x == y);
        };
        check_output([](auto... args) { return loop::copy_if(args...); },
                     [](auto... args) { return std::copy_if(args...); }, pred);
        check_output([](auto... args) { return loop::remove_copy(args...); },
                     [](auto... args) { return std::remove_copy(args...); }, T{0});
        check_output([](auto... args) { return loop::unique_copy(args...); },
                     [](auto... args) { return std::unique_copy(args...); });
    }
}

} // namespace

int main() {
    check_loops<std::uint8_t>();
    check_loops<std::uint16_t>();
    check_loops<std::uint32_t>();
    check_loops<std::uint64_t>();
}
