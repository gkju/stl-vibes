#include <vibes/algorithm.hpp>
#include "check.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <forward_list>
#include <functional>
#include <iterator>
#include <limits>
#include <list>
#include <numeric>
#include <random>
#include <string>
#include <utility>
#include <vector>

template<class T>
void search_cases() {
    std::mt19937 rng(801);
    constexpr int w = 64 / sizeof(T);
    for (int n = 0; n <= 4 * w + 3; ++n) {
        std::vector<T> input(n + 3);
        T* first = input.data() + 3;
        T* last = first + n;
        for (auto i = first; i != last; ++i) *i = static_cast<T>(rng() % 4);
        for (int len : {0, 1, 2, 3, 5, 8, 11, w - 1, w, w + 2, n, n + 1}) {
            std::vector<T> pattern(len + 1, T{1});
            T* p = pattern.data() + 1;
            if (n >= len) std::copy_n(first + (rng() % (n - len + 1)), len, p);
            for (int trial = 0; trial < 2; ++trial) {
                CHECK(vibes::search(first, last, p, p + len) == std::search(first, last, p, p + len));
                CHECK(vibes::find_end(first, last, p, p + len) == std::find_end(first, last, p, p + len));
                CHECK(vibes::find_first_of(first, last, p, p + len) == std::find_first_of(first, last, p, p + len));
                if (len) p[len / 2] = T{9};
            }
        }
        for (int run : {0, 3, w, w + 1, 2 * w, n}) {
            const int size = std::min(n, run);
            std::fill_n(first + (n - size) / 2, size, T{1});
            for (int count : {-1, 0, 1, 2, 3, 7, w - 1, w, w + 1, w * 2, size, size + 1})
                CHECK(vibes::search_n(first, last, count, T{1}) == std::search_n(first, last, std::max(count, 0), T{1})); // libc++ 22 can't take -1.
        }
    }
}

template<class T, class Compare>
void sorted_cases(Compare comp) {
    std::mt19937 rng(315);
    constexpr int w = 64 / sizeof(T);
    for (int trial = 0; trial < 800; ++trial) {
        const int n = rng() % 234, m = rng() % 265;
        std::vector<T> x(n + 1), y(m + 3), result(n + m + 3), expected(result);
        T* a = x.data() + 1;
        T* b = y.data() + 3;
        for (int i = 0; i < n; ++i) a[i] = static_cast<T>(trial % 2 ? i * 2 : rng() % 31);
        for (int i = 0; i < m; ++i) b[i] = static_cast<T>(trial % 2 ? i * 3 : rng() % 23);
        if (trial % 7 == 0 && n > w) a[w] = a[w - 1];
        if (trial % 11 == 0 && m > w) b[w] = b[w - 1];
        if (trial % 13 == 0) std::copy_n(a, std::min(n, m), b);
        if (trial % 17 == 0) std::fill_n(a, n, std::numeric_limits<T>::lowest());
        std::sort(a, a + n, comp);
        std::sort(b, b + m, comp);
        for (T key : {T{0}, T{1}, static_cast<T>(rng() % 39), std::numeric_limits<T>::min(),
                      std::numeric_limits<T>::max()}) {
            CHECK(vibes::equal_range(a, a + n, key, comp) == std::equal_range(a, a + n, key, comp));
            CHECK(vibes::upper_bound(a, a + n, key, comp) == std::upper_bound(a, a + n, key, comp));
            CHECK(vibes::binary_search(a, a + n, key, comp) == std::binary_search(a, a + n, key, comp));
        }
        CHECK(vibes::includes(a, a + n, b, b + m, comp) == std::includes(a, a + n, b, b + m, comp));
#define CHECK_MERGE(fn) do { \
        std::fill(result.begin(), result.end(), T{49}); \
        expected = result; \
        const auto got = vibes::fn(a, a+n, b, b+m, result.begin()+1, comp); \
        const auto want = std::fn(a, a+n, b, b+m, expected.begin()+1, comp); \
        CHECK(got-result.begin() == want-expected.begin()); \
        CHECK(result == expected); \
    } while (false)
        CHECK_MERGE(merge);
        std::copy_n(a, n, result.begin() + 1);
        std::copy_n(b, m, result.begin() + n + 1);
        vibes::inplace_merge(result.begin() + 1, result.begin() + 1 + n, result.begin() + 1 + n + m, comp);
        CHECK(result == expected);
        CHECK(vibes::lexicographical_compare_three_way(a, a + n, b, b + m) ==
              std::lexicographical_compare_three_way(a, a + n, b, b + m));
        CHECK_MERGE(set_union);
        CHECK_MERGE(set_difference);
        CHECK_MERGE(set_symmetric_difference);
        CHECK_MERGE(set_intersection);
#undef CHECK_MERGE
    }
}

// Few and many equal elements, at every distance from the edges of a register.
template<class T, class Compare>
void equal_runs(Compare comp) {
    std::mt19937 rng(77);
    for (int trial = 0; trial < 3000; ++trial) {
        std::vector<T> v;
        // Include a range just over 256 KiB for each element type.
        const std::size_t n = trial == 0 ? (1 << 18) / sizeof(T) + 1 : rng() % (trial % 4 ? 90 : 1500);
        for (int x = 1; v.size() < n; ++x) v.insert(v.end(), rng() % (trial % 3 ? 9 : 400), static_cast<T>(x % 120));
        if (std::floating_point<T> && trial % 5 == 0) v.insert(v.end(), rng() % 40, T(0)), v.insert(v.end(), rng() % 40, -T(0));
        std::sort(v.begin(), v.end(), comp);
        for (int i = 0; i < 12; ++i) {
            const T key = v.empty() || i < 2 ? static_cast<T>(i * 121) : v[rng() % v.size()];
            const auto expected = std::equal_range(v.begin(), v.end(), key, comp);
            CHECK(vibes::lower_bound(v.begin(), v.end(), key, comp) == expected.first);
            CHECK(vibes::upper_bound(v.begin(), v.end(), key, comp) == expected.second);
            CHECK(vibes::equal_range(v.begin(), v.end(), key, comp) == expected);
            CHECK(vibes::equal_range(v.begin(), v.end(), static_cast<int>(key), comp) == std::equal_range(v.begin(), v.end(), static_cast<int>(key), comp));
        }
        if constexpr (std::floating_point<T>) {
            const T nan = std::numeric_limits<T>::quiet_NaN();
            CHECK(vibes::lower_bound(v.begin(), v.end(), nan, comp) == v.begin());
            CHECK(vibes::upper_bound(v.begin(), v.end(), nan, comp) == v.end());
            CHECK(vibes::equal_range(v.begin(), v.end(), nan, comp) == std::equal_range(v.begin(), v.end(), nan, comp));

            // A run of NaNs in place of equal values preserves both partitions.
            if (!v.empty()) {
                const T key = v[v.size() / 2];
                const auto [lo, hi] = std::equal_range(v.begin(), v.end(), key, comp);
                std::fill(lo, hi, nan);
                CHECK(vibes::lower_bound(v.begin(), v.end(), key, comp) == lo);
                CHECK(vibes::upper_bound(v.begin(), v.end(), key, comp) == hi);
            }
        }
    }
}

// Every possible split, including a partial last vector and lengths on
// either side of the change in strategy at 256 KiB.
template<class T>
void long_bounds() {
    constexpr int limit = (1 << 18) / sizeof(T);
    for (int n : {65, 127, 128, 129, 1001, limit - 1, limit, limit + 1, limit + 2, 2 * limit - 3}) {
        std::vector<T> v(n);
        std::iota(v.begin(), v.end(), std::numeric_limits<T>::max() - n);
        CHECK(vibes::ranges::upper_bound(v, T{0}) == v.begin());
        CHECK(vibes::ranges::lower_bound(v, std::numeric_limits<T>::max()) == v.end());
        for (int i = 0; i < n; ++i) {
            const auto key = v[i];
            CHECK(vibes::ranges::lower_bound(v, key) == v.begin() + i);
            CHECK(vibes::ranges::upper_bound(v, key) == v.begin() + i + 1);
        }

        // Only the partition at the key matters. Each side can be unsorted.
        const int split = n / 3;
        for (int i = 0; i < n; ++i) v[i] = (i < split ? 0 : 3) + i % 2;
        CHECK(vibes::ranges::lower_bound(v, T{2}) == v.begin() + split);
        CHECK(vibes::ranges::upper_bound(v, T{2}) == v.begin() + split);
    }
}

void mixed_bounds() {
    for (int n : {65, 4097, 32767, 65535, 65536, 65537}) {
        std::vector<std::uint32_t> v(n);
        for (int i = 0; i < n; ++i) v[i] = 0x7fff'ffffu + i / 7;
        const auto check = [&](auto comp) {
            for (auto key : std::array<std::int64_t, 5>{-1, 0x7fff'ffff, 0x8000'0000, v[n / 2], 0x1'0000'0000}) {
                CHECK(vibes::ranges::lower_bound(v, key, comp) == std::ranges::lower_bound(v, key, comp));
                CHECK(vibes::ranges::upper_bound(v, key, comp) == std::ranges::upper_bound(v, key, comp));
            }
        };
        check(std::ranges::less{});
        check(std::less<>{});
        check(std::less<std::uint32_t>{});
        std::reverse(v.begin(), v.end());
        check(std::ranges::greater{});
        check(std::greater<>{});
        check(std::greater<std::uint32_t>{});
    }
}

// Elements without vector code: the host's answers, with no more comparisons.
void check_strings() {
    std::vector<std::string> words;
    for (int i = 0; i < 300; ++i) words.push_back(std::to_string(i / 3 * 2));
    std::sort(words.begin(), words.end());
    const std::list<std::string> linked(words.begin(), words.end());
    for (int i = -1; i < 202; ++i) {
        const auto key = std::to_string(i);
        int calls = 0;
        const auto counted = [&](const std::string& a, const std::string& b) { ++calls; return a < b; };
        const auto expected = std::equal_range(words.begin(), words.end(), key, counted);
        const int allowed = std::exchange(calls, 0);
        CHECK(vibes::equal_range(words.begin(), words.end(), key, counted) == expected && calls <= allowed);
        CHECK(vibes::equal_range(linked.begin(), linked.end(), key) == std::equal_range(linked.begin(), linked.end(), key));
    }
}

// iterator_traits has a value_type, but the two aliases disagree for
// indirectly_readable_traits. Classic binary searches still accept it.
struct legacy_iterator {
    using iterator_category = std::forward_iterator_tag;
    using value_type = int;
    using element_type = void;
    using difference_type = std::ptrdiff_t;
    using pointer = int*;
    using reference = int&;

    int* p{};
    int& operator*() const { return *p; }
    int* operator->() const { return p; }
    legacy_iterator& operator++() { ++p; return *this; }
    legacy_iterator operator++(int) { auto old = *this; ++p; return old; }
    bool operator==(const legacy_iterator&) const = default;
};

int main() {
    int a[]{0, 3, 3, 5};
    legacy_iterator first{a}, last{a + 4};
    CHECK(vibes::lower_bound(first, last, 3).p == a + 1);
    CHECK(vibes::upper_bound(first, last, 3).p == a + 3);
    CHECK(vibes::equal_range(first, last, 3) == std::equal_range(first, last, 3));
    check_strings();
    long_bounds<std::uint32_t>();
    long_bounds<std::uint64_t>();
    mixed_bounds();
    equal_runs<std::uint8_t>(std::less<>{});
    equal_runs<std::int16_t>(std::greater<>{});
    equal_runs<std::uint32_t>(std::less<>{});
    equal_runs<std::int64_t>(std::greater<std::int64_t>{});
    equal_runs<float>(std::less<float>{});
    equal_runs<double>(std::greater<>{});
    search_cases<std::uint8_t>();
    search_cases<std::int16_t>();
    search_cases<unsigned>();
    search_cases<std::int64_t>();
    sorted_cases<std::uint32_t>(std::less<>{});
    sorted_cases<std::uint64_t>(std::greater<>{});
    sorted_cases<int>(std::greater<int>{});
    sorted_cases<std::int64_t>(std::less<>{});
    sorted_cases<std::uint8_t>(std::less<>{});
    std::forward_list<int> values{1, 2, 4};
    CHECK(vibes::binary_search(values.begin(), values.end(), 2L));
    CHECK(*vibes::lower_bound(values.begin(), values.end(), 3L) == 4);
    CHECK(vibes::search(values.begin(), values.end(), std::default_searcher(values.begin(), values.end())) == values.begin());
}
