#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include "check.hpp"
#include "sizes.hpp"

#include <array>
#include <cstdint>
#include <cstring>
#include <forward_list>
#include <limits>
#include <random>
#include <span>
#include <vector>

struct item { int key; };
static_assert(std::same_as<decltype(vibes::ranges::find(std::vector<int>{}, 1)), std::ranges::dangling>);
static_assert(std::same_as<decltype(vibes::ranges::sort(std::vector<int>{})), std::ranges::dangling>);
static_assert(std::same_as<decltype(vibes::ranges::find(std::span<int>{}, 1)), std::span<int>::iterator>);
static_assert(!std::invocable<decltype(vibes::ranges::sort), std::forward_list<int>&>);
static_assert(!std::invocable<decltype(vibes::ranges::reverse), const std::vector<int>&>);

constexpr bool constant() {
    std::array<int, 34> a{};
    vibes::ranges::fill(a, 2);
    a[13] = 4;
    return vibes::ranges::count(a, 2) == 33 &&
           vibes::ranges::find(a.begin(), a.end(), 4) == a.begin() + 13 &&
           vibes::ranges::search_n(a, 20, 2).begin() == a.begin() + 14;
}
static_assert(constant());

// Values, compared as bytes so that the sign of a zero and NaN count.
template<class T>
void extremes() {
    std::mt19937 rng(23);
    const auto same = [](T x, T y) { return !std::memcmp(&x, &y, sizeof x); };
    for (int n : test_sizes<T>()) {
        if (!n) continue;
        for (int round = 0; round < 4; ++round) {
            std::vector<T> v(n);
            for (auto& x : v) x = static_cast<T>(rng() >> (round & 1 ? 30 : 0));
            if constexpr (std::floating_point<T>)
                for (auto& x : v) {
                    if (x == 0 && rng() % 2) x = -x;
                    if (round == 3 && rng() % 9 == 0) x = std::numeric_limits<T>::quiet_NaN();
                }
            const auto one_of = [&](T got, T plain, T of_std) { return same(got, plain) || (round == 3 && same(got, of_std)); };
            CHECK(one_of(vibes::ranges::min(v), *plain_min(v.begin(), v.end(), std::less{}), std::ranges::min(v)));
            CHECK(one_of(vibes::ranges::max(v), *plain_max(v.begin(), v.end(), std::less{}), std::ranges::max(v)));
            CHECK(one_of(vibes::ranges::max(v, std::ranges::greater{}), *plain_max(v.begin(), v.end(), std::greater{}), std::ranges::max(v, std::ranges::greater{})));
            // With NaN there is no order, and the standard leaves the result open.
            if (round == 3) continue;
            const auto got = vibes::ranges::minmax(v), want = std::ranges::minmax(v);
            CHECK(same(got.min, want.min) && same(got.max, want.max));
        }
    }
}

// Our kernel has to win against the host's overloads wherever it applies, or calls get slow
// and nothing else shows it.
int kernel_calls = 0;
inline constinit vibes::ranges::impl::algorithm<std::ranges::find, [](auto a, auto b, const auto& x) { ++kernel_calls; return std::find(a, b, x); }> counted{};
inline constinit vibes::ranges::impl::algorithm<std::ranges::sort,
    []<class I, vibes::ranges::impl::known_order<I> C = std::ranges::less>(I a, I b, C c = {}) { ++kernel_calls; std::sort(a, b, c); return b; }> counted_sort{};
struct with_member { int id; };

void dispatch() {
    std::vector<int> a{1, 2, 3};
    const std::vector<int> c = a;
    const int two = 2;
    int calls = 0;
    CHECK(counted(a, 2) == a.begin() + 1 && kernel_calls == ++calls);
    CHECK(counted(c, two) == c.begin() + 1 && kernel_calls == ++calls);
    CHECK(counted(a.begin(), a.end(), 2) == a.begin() + 1 && kernel_calls == ++calls);
    CHECK(*counted(std::span(a), 2) == 2 && kernel_calls == ++calls);
    int raw[] = {1, 2, 3};
    CHECK(counted(raw, 2) == raw + 1 && kernel_calls == ++calls);
    CHECK(counted(raw, raw + 3, 2) == raw + 1 && kernel_calls == ++calls);
    counted_sort(a, std::greater{});
    CHECK(a[0] == 3 && kernel_calls == ++calls);
    counted_sort(a.begin(), a.end(), std::ranges::less{});
    CHECK(a[0] == 1 && kernel_calls == ++calls);
    // The rest is the host's work.
    counted_sort(a, [](int x, int y) { return x > y; });
    counted_sort(a, std::ranges::less{}, std::identity{});
    CHECK(a[0] == 1 && kernel_calls == calls);
    CHECK(counted(a, 2, {}) == a.begin() + 1 && kernel_calls == calls);
    std::vector<with_member> m{{1}, {2}};
    CHECK(counted(m, 2, &with_member::id) == m.begin() + 1 && kernel_calls == calls);
    vibes::ranges::sort(m, {}, &with_member::id);
    vibes::ranges::sort(a, {});
}

template<class T>
void orders() {
    std::mt19937 rng(31);
    const auto same_as_std = [&](const std::vector<T>& v, auto order, auto key) {
        auto x = v, y = v;
        const auto both = [&](auto&& f, auto&& g) {
            f(x), g(y);
            CHECK(x == y);
        };
        CHECK(vibes::ranges::min_element(v, order) == std::ranges::min_element(v, order));
        CHECK(vibes::ranges::max_element(v, order) == std::ranges::max_element(v, order));
        CHECK(vibes::ranges::minmax_element(v, order).max == std::ranges::minmax_element(v, order).max);
        const auto middle = static_cast<std::ptrdiff_t>(v.size() / 3);
        vibes::ranges::nth_element(x, x.begin() + middle, order), std::ranges::nth_element(y, y.begin() + middle, order);
        CHECK(v.empty() || x[middle] == y[middle]);
        x = y = v;
        CHECK(vibes::ranges::partial_sort(x, x.begin() + middle, order) == x.end());
        std::ranges::partial_sort(y, y.begin() + middle, order);
        CHECK(std::equal(x.begin(), x.begin() + middle, y.begin()));
        x = y = v;
        both([&](auto& a) { CHECK(vibes::ranges::stable_sort(a, order) == a.end()); }, [&](auto& a) { std::ranges::stable_sort(a, order); });
        x = y = v;
        both([&](auto& a) { CHECK(vibes::ranges::sort(a.begin(), a.end(), order) == a.end()); }, [&](auto& a) { std::ranges::sort(a, order); });
        const auto a = vibes::ranges::equal_range(x, key, order), b = std::ranges::equal_range(x, key, order);
        CHECK(a.begin() == b.begin() && a.end() == b.end());
        CHECK(vibes::ranges::lower_bound(x, key, order) == b.begin() && vibes::ranges::upper_bound(x.begin(), x.end(), key, order) == b.end());
        CHECK(vibes::ranges::binary_search(x, key, order) == !b.empty());
    };
    for (int n : test_sizes<T>()) {
        std::vector<T> v(n);
        for (auto& x : v) x = static_cast<T>(rng() % 90);
        for (int key : {0, 40, 89, 300}) {
            same_as_std(v, std::greater{}, static_cast<T>(key));
            same_as_std(v, std::ranges::greater{}, key);
            same_as_std(v, std::greater<T>{}, static_cast<T>(key));
            same_as_std(v, std::less{}, static_cast<long long>(key));
            same_as_std(v, [](T x, T y) { return static_cast<int>(x) % 7 < static_cast<int>(y) % 7; }, static_cast<T>(key));
        }
    }
}

int main() {
    dispatch();
    orders<std::uint8_t>();
    orders<std::int16_t>();
    orders<std::uint32_t>();
    orders<std::int64_t>();
    orders<float>();
    orders<double>();
    extremes<std::uint8_t>();
    extremes<std::int16_t>();
    extremes<int>();
    extremes<std::uint64_t>();
    extremes<float>();
    extremes<double>();
    static_assert(vibes::ranges::min({3, 1, 2}) == 1 && vibes::ranges::max({3, 1, 2}, std::ranges::greater{}) == 1);
    static_assert(vibes::ranges::minmax({3, 1, 2}).max == 3 && vibes::ranges::min(4, 2) == 2);
    const int two[] = {5, 6};
    const int *const low = two, *const high = two + 1; // two values here, not a range
    CHECK(vibes::ranges::max(low, high) == high);
    std::array<item, 3> records{{{2}, {7}, {4}}};
    CHECK(vibes::ranges::find(records, 7, &item::key) == records.begin() + 1);
    vibes::ranges::sort(records, std::ranges::greater{}, &item::key);
    CHECK(records[0].key == 7 && records[2].key == 2);
    std::vector<int> a(545), b(117), dst(a.size() + b.size());
    std::iota(a.rbegin(), a.rend(), 1);
    std::iota(b.begin(), b.end(), 10);
    auto it = std::counted_iterator(a.begin(), 42);
    CHECK(vibes::ranges::find(it, std::default_sentinel, 1) == std::default_sentinel);
    CHECK(vibes::ranges::partial_sort(a.begin(), a.begin() + 3, a.end()) == a.end());
    CHECK(a[0] == 1 && a[2] == 3);
    CHECK(vibes::ranges::nth_element(a.begin(), a.begin() + 200, a.end()) == a.end());
    CHECK(a[200] == 201);
    CHECK(vibes::ranges::nth_element(a, a.begin() + 134) == a.end());
    CHECK(a[134] == 135);
    CHECK(vibes::ranges::sort(a) == a.end());
    CHECK(vibes::ranges::find_if(a, vibes::less_than{9}) == a.begin());
    CHECK(vibes::ranges::partition_copy(a, dst.begin(), dst.begin() + 10, vibes::less_than{11}).out1 == dst.begin() + 10);
    CHECK(vibes::ranges::copy_if(a, dst.begin(), vibes::less_than{33}).out == dst.begin() + 32);
    CHECK(vibes::ranges::lower_bound(a, 34) == a.begin() + 33);
    CHECK(vibes::ranges::equal_range(a, 34).size() == 1);
    CHECK(vibes::ranges::search(a, b).begin() == a.begin() + 9);
    CHECK(vibes::ranges::find_end(a.begin(), a.end(), b.begin(), b.end()).size() == b.size());
    CHECK(vibes::ranges::mismatch(a, b).in1 == a.begin());
    CHECK(vibes::ranges::includes(a, b));
    CHECK(vibes::ranges::merge(a, b, dst.begin()).out == dst.end());
    CHECK(std::ranges::is_sorted(dst));
    CHECK(vibes::ranges::set_intersection(a, b, dst.begin()).out == dst.begin() + b.size());
    CHECK(vibes::ranges::set_difference(a.begin(), a.end(), b.begin(), b.end(), dst.begin()).out ==
          dst.begin() + a.size() - b.size());
    auto z = vibes::ranges::transform(a, b, dst.begin(), std::plus<>{});
    CHECK(z.in1 == a.begin() + b.size() && z.in2 == b.end() && z.out == dst.begin() + b.size());
    CHECK(dst.front() == a.front() + b.front());
    CHECK(vibes::ranges::transform(a, dst.begin(), std::bit_not<>{}).out == dst.begin() + a.size());
    CHECK(dst.front() == ~a.front());
    int left[] = {1, 2, 3}, right[] = {9, 8};
    CHECK(vibes::ranges::swap_ranges(left, right).in1 == left + 2 && left[1] == 8);
    CHECK(vibes::ranges::rotate(left, left + 1).begin() == left + 2 && left[2] == 9);
    CHECK(vibes::ranges::rotate_copy(left, left + 1, dst.data()).out == dst.data() + 3);
    auto res = vibes::ranges::remove_if(a, vibes::less_than{42});
    CHECK(res.size() == 41 && a.front() == 42);
    std::vector<int> x;
    vibes::ranges::copy_if(b, std::back_inserter(x), [](int i){ return i < 13; });
    CHECK((x == std::vector<int>{10,11,12}));
}
