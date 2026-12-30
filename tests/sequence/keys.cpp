// Keys of another type than the elements, packed bools, byte sets, narrow scans.
#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include "check.hpp"
#include "sizes.hpp"

#include <cstdint>
#include <limits>
#include <random>
#include <ranges>

#if defined(__GNUC__)
#pragma GCC diagnostic ignored "-Wsign-compare"
#endif

template<class T, class K>
void mixed(const std::vector<T>& v, K key) {
    const auto a = v.begin(), b = v.end();
    CHECK(vibes::find(a, b, key) == std::find(a, b, key));
    CHECK(vibes::count(a, b, key) == std::count(a, b, key));
    auto x = v, y = v;
    x.erase(vibes::remove(x.begin(), x.end(), key), x.end());
    y.erase(std::remove(y.begin(), y.end(), key), y.end());
    CHECK(x == y);
    std::vector<T> out(y.size());
    CHECK(vibes::remove_copy(a, b, out.begin(), key) == out.end() && out == y);
    x = y = v;
    vibes::replace(x.begin(), x.end(), key, static_cast<K>(3));
    std::replace(y.begin(), y.end(), key, static_cast<K>(3));
    CHECK(x == y);
}

#if VIBES_AVX512
// The right answer alone doesn't show who gave it.
using vibes::detail::ordered_key;
static_assert(ordered_key<std::uint32_t, std::int64_t> && ordered_key<std::uint32_t, int> && ordered_key<std::uint64_t, int>);
static_assert(ordered_key<std::int64_t, std::uint32_t> && ordered_key<std::int16_t, std::uint8_t>);
static_assert(!ordered_key<int, unsigned> && !ordered_key<std::int64_t, std::uint64_t> && !ordered_key<std::int16_t, unsigned>);
#endif

template<class T, class K>
void bounds(std::vector<T> v, K key) {
    std::sort(v.begin(), v.end());
    CHECK(vibes::lower_bound(v.begin(), v.end(), key) == std::lower_bound(v.begin(), v.end(), key));
    CHECK(vibes::upper_bound(v.begin(), v.end(), key) == std::upper_bound(v.begin(), v.end(), key));
    CHECK(vibes::binary_search(v.begin(), v.end(), key) == std::binary_search(v.begin(), v.end(), key));
    std::reverse(v.begin(), v.end());
    // Converting negative elements to an unsigned key type can break the order.
    if (std::is_partitioned(v.begin(), v.end(), [&](T x) { return x > key; }) &&
        std::is_partitioned(v.begin(), v.end(), [&](T x) { return !(key > x); }))
        CHECK(vibes::equal_range(v.begin(), v.end(), key, std::greater<>{}) == std::equal_range(v.begin(), v.end(), key, std::greater<>{}));
}

template<class T>
void key_types() {
    std::mt19937 rng(3);
    using lim = std::numeric_limits<T>;
    for (int n : test_sizes<T>()) {
        std::vector<T> v(n);
        for (auto& x : v) x = rng() % 5 ? static_cast<T>(rng() % 6) : rng() % 2 ? lim::max() : lim::lowest();
        const auto all = [&](auto key) {
            mixed(v, key);
            bounds(v, key);
        };
        for (int key : {0, 2, 3, 5, -1, -128, 127, 255, 256, 65535, 1 << 24}) {
            all(key);
            all(static_cast<unsigned>(key));
            all(static_cast<long long>(key));
            all(static_cast<unsigned long long>(key));
            all(static_cast<std::int8_t>(key));
        }
        all(0x100000002ll);
        all(0x8000000000000000ull);
        mixed(v, true);
        if constexpr (std::floating_point<T>)
            for (double key : {0.0, -0.0, 2.0, 0.1, 1e300, -1e300, std::numeric_limits<double>::infinity(),
                               -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::quiet_NaN(),
                               static_cast<double>(lim::max())}) {
                all(key);
                all(static_cast<float>(std::min(std::max(key, -3e38), 3e38)));
            }
        else
            mixed(v, 2.5);
    }
    // The key may be an element of the range.
    std::vector<T> x(200);
    for (int i = 0; i < 200; ++i) x[i] = static_cast<T>(i % 7);
    auto y = x;
    CHECK(vibes::remove(x.begin(), x.end(), x[3]) - x.begin() == std::remove(y.begin(), y.end(), y[3]) - y.begin());
}

// Searches from the back.
template<class T>
void backwards() {
    std::mt19937 rng(17);
    for (int n : test_sizes<T>()) {
        for (int range : {3, 60}) {
            std::vector<T> v(n);
            for (auto& x : v) x = static_cast<T>(rng() % range);
            if constexpr (std::floating_point<T>)
                if (n) v[n / 2] = -T{0};
            const auto& c = v;
            const auto check = [&](auto key) {
                CHECK(vibes::find(v.rbegin(), v.rend(), key) == std::find(v.rbegin(), v.rend(), key));
                CHECK(vibes::find(c.rbegin(), c.rend(), key) == std::find(c.rbegin(), c.rend(), key));
            };
            for (int key : {0, 1, 2, 59, 99, -1}) check(key), check(static_cast<T>(key));
        }
    }
}

template<class T>
struct own_allocator : std::allocator<T> {
    template<class U> struct rebind { using other = own_allocator<U>; };
    own_allocator() = default;
    template<class U> own_allocator(const own_allocator<U>&) {}
};

template<class A>
void packed() {
    std::mt19937 rng(9);
    for (int density : {0, 1, 50, 99, 100}) {
        for (int n : {0, 1, 63, 64, 65, 127, 128, 200, 1000}) {
            std::vector<bool, A> v(n);
            for (int i = 0; i < n; ++i) v[i] = static_cast<int>(rng() % 100) < density;
            const auto& c = v;
#if __cplusplus > 202002L
            for (int by : {0, 1, 2, n / 2, n - 1, n}) {
                if (by < 0 || by > n) continue;
                auto x = v, y = v, z = v;
                const auto at = std::rotate(x.begin(), x.begin() + by, x.end()) - x.begin();
                CHECK(vibes::ranges::rotate(y, y.begin() + by).begin() - y.begin() == at && x == y);
                CHECK(vibes::ranges::rotate(z.begin(), z.begin() + by, z.end()).begin() - z.begin() == at && x == z);
            }
#endif
            CHECK(vibes::ranges::count(v, true) == std::count(v.begin(), v.end(), true));
            CHECK(vibes::ranges::find(c, true) == std::find(c.begin(), c.end(), true));
            for (int i = 0; i <= n; i += 1 + static_cast<int>(rng() % 7)) {
                for (int j = i; j <= n; j += 1 + static_cast<int>(rng() % 31)) {
                    for (bool key : {false, true}) {
                        CHECK(vibes::count(v.begin() + i, v.begin() + j, key) == std::count(v.begin() + i, v.begin() + j, key));
                        CHECK(vibes::find(c.begin() + i, c.begin() + j, key) == std::find(c.begin() + i, c.begin() + j, key));
                    }
                    CHECK(vibes::count(v.begin() + i, v.begin() + j, 1) == std::count(v.begin() + i, v.begin() + j, 1));
                    CHECK(vibes::find(v.begin() + i, v.begin() + j, 2) == v.begin() + j);
                    CHECK(vibes::ranges::find(v.begin() + i, v.begin() + j, 2) == v.begin() + j);
                    CHECK(vibes::count(v.begin() + i, v.begin() + j, 2) == 0 && vibes::ranges::count(v, 2) == 0);
                    CHECK(vibes::find(c.begin() + i, c.begin() + j, 0.5) == c.begin() + j && vibes::count(c.begin(), c.end(), 0.5) == 0);
                    CHECK(vibes::ranges::find(v.begin() + i, v.begin() + j, 2, std::identity()) == v.begin() + j);
                    CHECK(vibes::remove(v.begin() + i, v.begin() + j, 2) == v.begin() + j);
                    // The same bits at another offset, then with one of them changed.
                    std::vector<bool, A> w(rng() % 70);
                    const auto at = static_cast<std::ptrdiff_t>(w.size());
                    w.insert(w.end(), v.begin() + i, v.begin() + j);
                    const auto same = [&](auto first) {
                        const auto a = v.begin() + i, b = v.begin() + j;
                        const auto last = first + (j - i);
                        const bool r = vibes::equal(a, b, first);
                        CHECK(vibes::equal(a, b, first, last) == r && vibes::equal(a, b, first, std::equal_to<>()) == r);
                        CHECK(vibes::equal(a, b, first, last, std::equal_to<bool>()) == r && vibes::ranges::equal(a, b, first, last) == r);
                        CHECK(vibes::ranges::equal(std::ranges::subrange(a, b), std::ranges::subrange(first, last)) == r);
#if __cplusplus > 202002L
                        CHECK(vibes::ranges::ends_with(v.begin(), b, first, last) == r);
#endif
                        return r;
                    };
                    CHECK(same(w.cbegin() + at));
                    if (i == j) continue;
                    w[at + static_cast<int>(rng() % (j - i))].flip();
                    CHECK(!same(w.begin() + at) && !same(w.cbegin() + at));
                }
            }
        }
    }
}

template<class T>
void byte_sets() {
    std::mt19937 rng(21);
    for (int n : test_sizes<T>()) {
        std::vector<T> v(n);
        for (auto& x : v) x = static_cast<T>(rng());
        for (int m : {0, 1, 4, 5, 9, 33, 100, 256}) {
            std::vector<T> keys(m);
            for (int range : {4, 256}) {
                for (auto& x : keys) x = static_cast<T>(rng() % range + 256 - range);
                CHECK(vibes::find_first_of(v.begin(), v.end(), keys.begin(), keys.end()) ==
                      std::find_first_of(v.begin(), v.end(), keys.begin(), keys.end()));
            }
        }
    }
}

template<class T>
void narrow() {
    std::mt19937 rng(8);
    for (int n : test_sizes<T>()) {
        std::vector<T> v(n), got(n + 1, T{1}), want(got);
        // Signed sums of int and wider types must not overflow.
        for (auto& x : v) x = static_cast<T>(sizeof(T) < 4 || std::unsigned_integral<T> ? rng() : rng() % 1000);
        const auto a = v.begin(), b = v.end();
        const auto check = [&](auto op) {
            vibes::partial_sum(a, b, got.begin(), op);
            std::partial_sum(a, b, want.begin(), op);
            CHECK(got == want);
            vibes::inclusive_scan(a, b, got.begin(), op, T{77});
            std::inclusive_scan(a, b, want.begin(), op, T{77});
            CHECK(got == want);
            vibes::exclusive_scan(a, b, got.begin(), T{77}, op);
            std::exclusive_scan(a, b, want.begin(), T{77}, op);
            CHECK(got == want);
        };
        check(std::plus<>{});
        check(std::bit_or<>{});
        check(std::bit_and<T>{});
        check(std::bit_xor<>{});
        vibes::adjacent_difference(a, b, got.begin());
        std::adjacent_difference(a, b, want.begin());
        CHECK(got == want);
    }
}

int main() {
    key_types<std::uint8_t>();
    key_types<std::int16_t>();
    key_types<int>();
    key_types<std::uint16_t>();
    key_types<std::uint32_t>();
    key_types<std::int64_t>();
    key_types<std::uint64_t>();
    key_types<float>();
    key_types<double>();
    backwards<std::uint8_t>();
    backwards<std::int16_t>();
    backwards<int>();
    backwards<std::uint64_t>();
    backwards<float>();
    backwards<double>();
    packed<std::allocator<bool>>();
    packed<own_allocator<bool>>();
    byte_sets<char>();
    byte_sets<std::uint8_t>();
    byte_sets<std::int16_t>();
    narrow<std::uint8_t>();
    narrow<std::int8_t>();
    narrow<std::uint16_t>();
    narrow<std::int16_t>();
    narrow<int>();
    narrow<std::uint64_t>();
}
