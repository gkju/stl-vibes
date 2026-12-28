#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include "check.hpp"
#include "sizes.hpp"

#include <array>
#include <forward_list>
#include <vector>

int main() {
    std::array a{1, 2, 1, 3};
    std::array b{1, 2};
    std::array c{1, 3};
#ifdef __cpp_lib_ranges_contains
    CHECK(vibes::ranges::contains(a, 2));
    CHECK(vibes::ranges::contains_subrange(a, c));
#endif
#ifdef __cpp_lib_ranges_find_last
    CHECK(vibes::ranges::find_last(a, 1).begin() == a.begin() + 2);
    CHECK(vibes::ranges::find_last_if(a, [](int x) { return x < 3; }).size() == 2);
    CHECK(vibes::ranges::find_last_if_not(a, [](int x) { return x == 3; }).size() == 2);
#endif
#if defined(__cpp_lib_ranges_contains) && defined(__cpp_lib_ranges_find_last)
    for (int n : test_sizes<int>()) {
        std::vector<int> v(n), part;
        for (int i = 0; i < n; ++i) v[i] = i * 7919 % 50;
        for (int key : {0, 1, 49, 50}) {
            CHECK(vibes::ranges::contains(v, key) == std::ranges::contains(v, key));
            CHECK(vibes::ranges::find_last(v, key).begin() == std::ranges::find_last(v, key).begin());
            CHECK(vibes::ranges::find_last(v.begin(), v.end(), key).end() == v.end());
        }
        CHECK(vibes::ranges::contains_subrange(v, part));
        if (n > 3) part.assign(v.end() - 3, v.end());
        CHECK(vibes::ranges::contains_subrange(v, part));
        part.push_back(50);
        CHECK(!vibes::ranges::contains_subrange(v, part));
    }
    static_assert(std::same_as<decltype(vibes::ranges::find_last(std::vector<int>{}, 1)), std::ranges::dangling>);
#endif
#ifdef __cpp_lib_ranges_fold
    CHECK(vibes::ranges::fold_left(a, 1, std::plus{}) == 8);
    CHECK(vibes::ranges::fold_left_first(a, std::plus{}).value() == 7);
    CHECK(vibes::ranges::fold_left_with_iter(a, 1, std::plus{}).in == a.end());
    CHECK(vibes::ranges::fold_left_first_with_iter(a, std::plus{}).value == 7);
    CHECK(vibes::ranges::fold_right(a, 1, std::plus{}) == 8);
    CHECK(vibes::ranges::fold_right_last(a, std::plus{}).value() == 7);
#endif
#if __cplusplus > 202002L || (defined(_MSVC_LANG) && _MSVC_LANG > 202002L)
    CHECK(vibes::ranges::starts_with(a, b));
    CHECK(vibes::ranges::ends_with(a, c));
    CHECK(!vibes::ranges::ends_with(a, b));
    CHECK(!vibes::ranges::ends_with(b, a));
    CHECK(vibes::ranges::starts_with(a.begin(), a.end(), b.begin(), b.end()));
    std::forward_list<int> values{1, 2, 1, 3};
    CHECK(vibes::ranges::ends_with(values, c));
    struct box { int value; };
    std::array boxes{box{1}, box{3}};
    CHECK(vibes::ranges::ends_with(a, boxes, std::ranges::equal_to{}, std::identity{}, &box::value));
    static_assert(std::same_as<decltype(vibes::ranges::shift_left(std::vector<int>{}, 1)), std::ranges::dangling>);
    auto left = vibes::ranges::shift_left(a, 1);
    CHECK(left.begin() == a.begin() && left.size() == 3 && a[0] == 2);
    auto right = vibes::ranges::shift_right(a, 1);
    CHECK(right.end() == a.end() && right.size() == 3 && a[1] == 2);
    CHECK(vibes::ranges::shift_left(a, 8).begin() == a.begin());
    CHECK(vibes::ranges::shift_right(a, 8).begin() == a.end());
    CHECK(vibes::ranges::shift_left(std::counted_iterator(a.begin(), 3), std::default_sentinel, 1).size() == 2);
#endif
#ifdef __cpp_lib_ranges_iota
    auto [out, value] = vibes::ranges::iota(a, 11);
    CHECK(out == a.end() && value == 15 && a.back() == 14);
#endif
}
