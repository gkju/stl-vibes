// Float and double against std, with signed zeros and, where std has an answer, NaN.
#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include "check.hpp"
#include "sizes.hpp"
#include "../nan.hpp"

#include <cmath>
#include <cstring>
#include <limits>
#include <random>

template<class T>
bool same_bits(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size() == b.size() && (a.empty() || !std::memcmp(a.data(), b.data(), a.size() * sizeof(T)));
}

enum class kind { plain, ties, zeros, nan, nan_first, equal };

template<class T>
std::vector<T> values(std::mt19937& rng, int n, kind k) {
    std::vector<T> v(n);
    const auto nan = std::numeric_limits<T>::quiet_NaN();
    for (auto& x : v) {
        const auto r = static_cast<int>(rng() % 2000) - 1000;
        x = k == kind::plain ? static_cast<T>(r) / 8 : static_cast<T>(r % 5);
        if (k == kind::zeros && rng() % 2) x = rng() % 2 ? T{0} : -T{0};
        if (k == kind::equal) x = 3;
        if ((k == kind::nan || k == kind::nan_first) && rng() % 4 == 0) x = nan;
        if (rng() % 64 == 0) x = rng() % 2 ? std::numeric_limits<T>::infinity() : -std::numeric_limits<T>::infinity();
    }
    if (n && k == kind::nan) v[0] = 1;
    if (n && k == kind::nan_first) v[0] = nan;
    return v;
}

template<class T, class C>
void extremes(const std::vector<T>& v, bool numbers, C comp) {
    const auto a = v.begin(), b = v.end();
    // With NaN the std of MSVC gives another answer than a loop. Without AVX-512 ours is that one.
    const auto low = vibes::min_element(a, b, comp), high = vibes::max_element(a, b, comp);
    CHECK(low == plain_min(a, b, comp) || (!numbers && low == std::min_element(a, b, comp)));
    CHECK(high == plain_max(a, b, comp) || (!numbers && high == std::max_element(a, b, comp)));
    if (numbers) CHECK(vibes::minmax_element(a, b, comp) == std::minmax_element(a, b, comp));
}

// Compare a set operation or merge on a and b with std, bit by bit.
#define CHECK_SET(name) do { \
        std::vector<T> got(a.size() + b.size() + 16, T{7}), want(got); \
        const auto x = vibes::name(a.begin(), a.end(), b.begin(), b.end(), got.begin(), comp); \
        const auto y = std::name(a.begin(), a.end(), b.begin(), b.end(), want.begin(), comp); \
        CHECK(x - got.begin() == y - want.begin() && same_bits(got, want)); \
    } while (false)

template<class T, class C>
void sorted(std::mt19937& rng, int n, kind k, C comp) {
    auto a = values<T>(rng, n, k), b = values<T>(rng, static_cast<int>(rng() % (n + 9)), k);
    auto stable = a, expected = a;
    vibes::stable_sort(stable.begin(), stable.end(), comp);
    std::stable_sort(expected.begin(), expected.end(), comp);
    CHECK(same_bits(stable, expected));
    a = expected;
    std::stable_sort(b.begin(), b.end(), comp);
    if (rng() % 2) {
        // Unique values, up to zeros of either sign, reach the vector set operations.
        a.erase(std::unique(a.begin(), a.end()), a.end());
        b.erase(std::unique(b.begin(), b.end()), b.end());
    }
    const auto i = a.begin(), e = a.end(), j = b.begin(), f = b.end();
    CHECK_SET(merge);
    CHECK_SET(set_union);
    CHECK_SET(set_intersection);
    CHECK_SET(set_difference);
    CHECK_SET(set_symmetric_difference);
    CHECK(vibes::includes(i, e, j, f, comp) == std::includes(i, e, j, f, comp));
    std::vector<T> part;
    for (auto x : a) if (rng() % 3) part.push_back(rng() % 2 ? x : x + T{0});
    CHECK(vibes::includes(i, e, part.begin(), part.end(), comp) == std::includes(i, e, part.begin(), part.end(), comp));
    auto whole = a;
    whole.insert(whole.end(), j, f);
    auto want = whole;
    vibes::inplace_merge(whole.begin(), whole.begin() + (e - i), whole.end(), comp);
    std::inplace_merge(want.begin(), want.begin() + (e - i), want.end(), comp);
    CHECK(same_bits(whole, want));
    for (T key : {T{0}, -T{0}, T{2}, T{-3}, T(0.25), std::numeric_limits<T>::infinity(),
                  -std::numeric_limits<T>::infinity(), std::numeric_limits<T>::quiet_NaN()}) {
        CHECK(vibes::lower_bound(i, e, key, comp) == std::lower_bound(i, e, key, comp));
        CHECK(vibes::upper_bound(i, e, key, comp) == std::upper_bound(i, e, key, comp));
        CHECK(vibes::equal_range(i, e, key, comp) == std::equal_range(i, e, key, comp));
        CHECK(vibes::binary_search(i, e, key, comp) == std::binary_search(i, e, key, comp));
    }
    auto heap = values<T>(rng, n, k);
    std::make_heap(heap.begin(), heap.end(), comp);
    CHECK(vibes::is_heap(heap.begin(), heap.end(), comp));
    if (n) heap[rng() % n] = 2;
    CHECK(vibes::is_heap_until(heap.begin(), heap.end(), comp) == std::is_heap_until(heap.begin(), heap.end(), comp));
}

template<class T>
void compared(const std::vector<T>& v, std::mt19937& rng) {
    auto w = v;
    const auto check = [&] {
        for (auto end : {w.end(), w.begin() + w.size() / 2}) {
            CHECK(vibes::lexicographical_compare(v.begin(), v.end(), w.begin(), end) ==
                  std::lexicographical_compare(v.begin(), v.end(), w.begin(), end));
            CHECK(vibes::lexicographical_compare(w.begin(), end, v.begin(), v.end(), std::less<>{}) ==
                  std::lexicographical_compare(w.begin(), end, v.begin(), v.end(), std::less<>{}));
            CHECK(vibes::lexicographical_compare_three_way(v.begin(), v.end(), w.begin(), end) ==
                  std::lexicographical_compare_three_way(v.begin(), v.end(), w.begin(), end));
        }
    };
    check();
    for (int trial = 0; trial < 3 && !v.empty(); ++trial) {
        w = v;
        w[rng() % w.size()] = static_cast<T>(static_cast<int>(rng() % 9) - 4);
        check();
    }
}

template<class T>
void sums(std::mt19937& rng, int n) {
    // Whole numbers this small add exactly in any grouping, so all orders agree.
    std::vector<T> v(n), u(n), got(n + 1, T{9}), want(got);
    for (auto& x : v) x = static_cast<T>(static_cast<int>(rng() % 200) - 100);
    for (auto& x : u) x = static_cast<T>(static_cast<int>(rng() % 9) - 4);
    const auto a = v.begin(), b = v.end();
    const T init = 5;
#define CHECK_SCAN(name, ...) do { \
        CHECK(vibes::name(a, b, got.begin(), __VA_ARGS__) == got.begin() + n); \
        std::name(a, b, want.begin(), __VA_ARGS__); \
        CHECK(got == want); \
    } while (false)
    CHECK_SCAN(inclusive_scan, std::plus<>{});
    CHECK_SCAN(inclusive_scan, std::plus<T>{}, init);
    CHECK_SCAN(exclusive_scan, init);
    CHECK_SCAN(transform_exclusive_scan, init, std::plus<>{}, std::negate<>{});
    CHECK_SCAN(transform_inclusive_scan, std::plus<>{}, std::negate<>{});
#undef CHECK_SCAN
    auto in_place = v;
    vibes::inclusive_scan(in_place.begin(), in_place.end(), in_place.begin());
    std::inclusive_scan(a, b, want.begin());
    CHECK(std::equal(in_place.begin(), in_place.end(), want.begin()));

    // These depend on the order of additions, so they must match bit for bit.
    for (auto& x : v) x = static_cast<T>(rng()) / 7;
    vibes::partial_sum(a, b, got.begin());
    std::partial_sum(a, b, want.begin());
    CHECK(same_bits(got, want));
    CHECK(vibes::accumulate(a, b, T{1}) == std::accumulate(a, b, T{1}));
    CHECK(vibes::inner_product(a, b, u.begin(), T{1}) == std::inner_product(a, b, u.begin(), T{1}));
    vibes::adjacent_difference(a, b, got.begin());
    std::adjacent_difference(a, b, want.begin());
    CHECK(same_bits(got, want));
    in_place = v;
    vibes::adjacent_difference(in_place.begin(), in_place.end(), in_place.begin());
    CHECK(std::equal(in_place.begin(), in_place.end(), want.begin()));

    for (auto& x : v) x = static_cast<T>(static_cast<int>(rng() % 60) - 30);
    const auto larger = [](T x, T y) { return x < y ? y : x; };
    CHECK(vibes::reduce(a, b, T{-50}, larger) == std::reduce(a, b, T{-50}, larger));
    CHECK(vibes::reduce(a, b, init) == std::reduce(a, b, init));
    const auto square = [](T x) { return x * x; };
    CHECK(vibes::transform_reduce(a, b, init, std::plus<>{}, square) == std::transform_reduce(a, b, init, std::plus<>{}, square));
    const auto gap = [](T x, T y) { return std::abs(x - y); };
    CHECK(vibes::transform_reduce(a, b, u.begin(), init, std::plus<>{}, gap) ==
          std::transform_reduce(a, b, u.begin(), init, std::plus<>{}, gap));
    CHECK(vibes::transform_reduce(a, b, u.begin(), T{0}, larger, gap) ==
          std::transform_reduce(a, b, u.begin(), T{0}, larger, gap));
    std::vector<int> whole(n, 3);
    const auto half = [](int x) { return static_cast<T>(x) / 2; };
    CHECK(vibes::transform_reduce(whole.begin(), whole.end(), T{0}, std::plus<>{}, half) == static_cast<T>(n) * T(1.5));

    // An empty or all-negative-zero sum keeps the sign that ordered addition gives.
    std::vector<T> minus(n, -T{0});
    vibes::inclusive_scan(minus.begin(), minus.end(), minus.begin());
    for (T x : minus) CHECK(std::signbit(x));
}

#if VIBES_SORT_AVX512
// NaN put into sorted ranges. The standard promises nothing for them, but std goes through
// both ranges in a fixed way, and programs shouldn't get another answer from us.
template<class T, class C>
void sets_with_nan(std::mt19937& rng, C comp) {
    const auto nan = std::numeric_limits<T>::quiet_NaN(), infinity = std::numeric_limits<T>::infinity();
    const auto keys = [&](std::size_t most) {
        std::vector<T> v(rng() % most);
        // Few different values bring repeated keys and ranges without zeros or of one sign.
        const int span = rng() % 3 ? 100'000 : 1 + static_cast<int>(rng() % 40);
        const int least = rng() % 3 ? -span / 2 : rng() % 2 ? 1 : -span;
        for (T& x : v) {
            x = static_cast<T>(least + static_cast<int>(rng() % span)) / 4;
            if (least < 0 && rng() % 50 == 0) x = rng() % 2 ? T{0} : -T{0};
            if (rng() % 100 == 0) x = rng() % 2 ? infinity : -infinity;
        }
        std::sort(v.begin(), v.end(), comp);
        return v;
    };
    const auto add_nan = [&](std::vector<T>& v) {
        const auto one_in = rng() % 8 == 0 ? 1 : rng() % 2 ? 1 + rng() % 30 : 1 + rng() % (v.size() + 1);
        for (T& x : v) if (rng() % one_in == 0) x = rng() % 2 ? nan : -nan;
    };
    for (int i = 0; i < 6000; ++i) {
        const std::size_t most = i % 20 ? 200 : 5000;
        auto a = keys(most), b = keys(most);
        if (rng() % 4 == 0) {
            b.clear();
            for (T x : a) if (rng() % 3) b.push_back(x);
        }
        if (rng() % 4) add_nan(a);
        if (rng() % 4) add_nan(b);
        CHECK_SET(set_union);
#ifdef _LIBCPP_VERSION
        // libc++ jumps ahead in this one, so what it finds past a NaN depends on where it starts. We start it
        // at the first NaN.
        const auto is_nan = [](T x) { return x != x; };
        if (std::none_of(a.begin(), a.end(), is_nan) && std::none_of(b.begin(), b.end(), is_nan))
#endif
        CHECK_SET(set_intersection);
        CHECK_SET(set_difference);
        CHECK_SET(set_symmetric_difference);
        CHECK(vibes::includes(a.begin(), a.end(), b.begin(), b.end(), comp) ==
              std::includes(a.begin(), a.end(), b.begin(), b.end(), comp));
    }
}

template<class T>
void nan_loses_no_keys() {
    std::mt19937_64 rng(78);
    const auto all = [&](std::size_t n, auto comp) {
        const auto k = static_cast<std::ptrdiff_t>(rng() % (n + 1));
        check_with_nan<T>(n, rng, [&](T* a, T* b) { vibes::nth_element(a, a + k, b, comp); });
        check_with_nan<T>(n, rng, [&](T* a, T* b) { vibes::partial_sort(a, a + k, b, comp); });
        check_with_nan<T>(n, rng, [&](T* a, T* b) { vibes::stable_sort(a, b, comp); });
    };
    for (std::size_t n = 0; n < 1100; ++n) for (int i = 0; i < (n < 260 ? 8 : 1); ++i) {
        all(n, std::less<>{});
        all(n, std::greater<>{});
    }
    all(50'000, std::less<>{});
}
#endif

template<class T>
void check() {
    std::mt19937 rng(77);
#if VIBES_SORT_AVX512
    nan_loses_no_keys<T>();
    sets_with_nan<T>(rng, std::less<>{});
    sets_with_nan<T>(rng, std::greater<>{});
#endif
    auto sizes = test_sizes<T>();
    for (int n : {4095, 4096, 4097, 9001}) sizes.push_back(n);
    for (int n : sizes) {
        for (kind k : {kind::plain, kind::ties, kind::zeros, kind::nan, kind::nan_first, kind::equal}) {
            const auto v = values<T>(rng, n, k);
            const bool numbers = k != kind::nan && k != kind::nan_first;
            extremes(v, numbers, std::less<>{});
            extremes(v, numbers, std::greater<>{});
            compared(v, rng);
            if (numbers && n < 1100) {
                sorted<T>(rng, n, k, std::less<>{});
                sorted<T>(rng, n, k, std::greater<T>{});
            }
        }
        if (n < 1100) sums<T>(rng, n);
    }
}

int main() {
#ifdef TEST_DOUBLE
    check<double>();
#else
    check<float>();
#endif
}
