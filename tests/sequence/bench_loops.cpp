#include "../../bench/sequence/loops.hpp"
#include "check.hpp"

#include <cstdint>
#include <functional>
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
        CHECK(loop::search_n(a, b, 2, T{0}) == std::search_n(a, b, 2, T{0}));
        CHECK(loop::find_first_of(a, b, c, other.cend()) == std::find_first_of(a, b, c, other.cend()));
        CHECK(loop::reduce(a, b, T{}, std::bit_xor<>{}) == std::reduce(a, b, T{}, std::bit_xor<>{}));
        CHECK(loop::transform_reduce(a, b, c, T{}) == std::transform_reduce(a, b, c, T{}));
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
        CHECK(loop::is_sorted_until(a, b) == std::is_sorted_until(a, b));
        CHECK(loop::inner_product(a, b, c, T{1}) == std::inner_product(a, b, c, T{1}));
        std::vector<T> x(n), y(n), yes(n), no(n);
        auto got = loop::partition_copy(a, b, x.begin(), y.begin(), pred);
        auto ref = std::partition_copy(a, b, yes.begin(), no.begin(), pred);
        CHECK(x == yes && y == no);
        CHECK(got.first - x.begin() == ref.first - yes.begin());
        CHECK(got.second - y.begin() == ref.second - no.begin());
        loop::fill(x.begin(), x.end(), T{9});
        std::fill(yes.begin(), yes.end(), T{9});
        CHECK(x == yes);
        loop::iota(x.begin(), x.end(), T{7});
        std::iota(yes.begin(), yes.end(), T{7});
        CHECK(x == yes);
        CHECK(loop::transform(a, b, c, x.begin(), std::plus<>{}) == x.end());
        std::transform(a, b, c, yes.begin(), std::plus<>{});
        CHECK(x == yes);
        check_output([](auto... args) { return loop::replace_copy_if(args...); },
                     [](auto... args) { return std::replace_copy_if(args...); }, pred, T{9});
        check_output([](auto... args) { return loop::reverse_copy(args...); },
                     [](auto... args) { return std::reverse_copy(args...); });
        check_output([](auto... args) { return loop::inclusive_scan(args...); },
                     [](auto... args) { return std::inclusive_scan(args...); });
        check_output([](auto... args) { return loop::exclusive_scan(args...); },
                     [](auto... args) { return std::exclusive_scan(args...); }, T{7});
        check_output([](auto... args) { return loop::adjacent_difference(args...); },
                     [](auto... args) { return std::adjacent_difference(args...); });
        check_output([](auto... args) { return loop::copy_if(args...); },
                     [](auto... args) { return std::copy_if(args...); }, pred);
        check_output([](auto... args) { return loop::remove_copy(args...); },
                     [](auto... args) { return std::remove_copy(args...); }, T{0});
        check_output([](auto... args) { return loop::transform_inclusive_scan(args...); },
                     [](auto... args) { return std::transform_inclusive_scan(args...); }, std::bit_xor<T>{}, std::bit_not<T>{});
        check_output([](auto... args) { return loop::unique_copy(args...); },
                     [](auto... args) { return std::unique_copy(args...); });

        std::sort(input.begin(), input.end());
        std::sort(other.begin(), other.end());
        const auto d = other.cend();
        x.resize(2 * n);
        y.resize(2 * n);
#define CHECK_PAIR(name) do { \
        auto l = loop::name(a, b, c, d, x.begin()); \
        auto r = std::name(a, b, c, d, y.begin()); \
        CHECK(l - x.begin() == r - y.begin() && x == y); \
    } while (false)
        CHECK_PAIR(merge);
        CHECK_PAIR(set_intersection);
        CHECK_PAIR(set_difference);
        CHECK_PAIR(set_union);
        CHECK_PAIR(set_symmetric_difference);
#undef CHECK_PAIR
    }
}

} // namespace

int main() {
    check_loops<std::uint8_t>();
    check_loops<std::uint16_t>();
    check_loops<std::uint32_t>();
    check_loops<std::uint64_t>();
}
