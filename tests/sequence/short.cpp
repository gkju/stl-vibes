// Short inputs, where the last or only vector is a partial one.
#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include "check.hpp"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <memory>
#include <random>
#include <vector>

template<class T>
bool same_bits(const T* a, const T* b, std::size_t n) {
    return !n || !std::memcmp(a, b, n * sizeof(T));
}

template<class T>
void counting() {
    using lim = std::numeric_limits<T>;
    constexpr T edge = static_cast<T>(std::int64_t{1} << lim::digits);
    for (T start : {T{0}, -T{0}, T{3}, T{-20}, T(0.5), T(-0.1), T(1e9), edge, -edge, edge - 40, edge - 100, 40 - edge,
                    lim::infinity(), lim::max(), lim::denorm_min()})
        for (int n = 0; n < 100; ++n) {
            std::vector<T> a(n + 1, T{7}), b(a);
            vibes::iota(a.data(), a.data() + n, start);
            std::iota(b.data(), b.data() + n, start);
            CHECK(same_bits(a.data(), b.data(), n + 1));
        }
}

template<class T>
void check(std::mt19937& rng) {
    // Few different values, among them the ones a kernel may use as padding.
    using lim = std::numeric_limits<T>;
    const T last = lim::has_infinity ? lim::infinity() : lim::max();
    const T first = lim::has_infinity ? -lim::infinity() : lim::min();
    const T pool[] = {T(1), T(2), T(3), T(50), T(0), first, last, static_cast<T>(-1), static_cast<T>(-7), -T(0)};
    const auto fill = [&](int n) {
        const auto kinds = 1 + rng() % std::size(pool);
        // An allocation of the exact size lets a sanitizer see reads past the end.
        std::unique_ptr<T[]> v(new T[n]);
        for (int i = 0; i < n; ++i) v[i] = pool[rng() % kinds];
        return v;
    };
    for (int n = 0; n <= 150; ++n)
        for (int trial = 0; trial < 20; ++trial) {
            const auto v = fill(n);
            const auto a = v.get(), e = a + n;
            const int m = rng() % 40;
            const auto keys = fill(m);
            CHECK(vibes::find_first_of(a, e, keys.get(), keys.get() + m) == std::find_first_of(a, e, keys.get(), keys.get() + m));
            const T key = pool[rng() % std::size(pool)], other = pool[rng() % std::size(pool)];
            CHECK(vibes::find(a, e, key) == std::find(a, e, key));
            CHECK(vibes::count(a, e, key) == std::count(a, e, key));
            std::vector<T> x(a, e), y(x);
            vibes::replace(x.begin(), x.end(), key, other);
            std::replace(y.begin(), y.end(), key, other);
            CHECK(same_bits(x.data(), y.data(), n));

            x.assign(a, e), y = x;
            x.erase(vibes::unique(x.begin(), x.end()), x.end());
            y.erase(std::unique(y.begin(), y.end()), y.end());
            CHECK(x.size() == y.size() && same_bits(x.data(), y.data(), x.size()));
            const int middle = n ? rng() % (n + 1) : 0;
            const auto turned = fill(n), expected = std::make_unique<T[]>(n);
            std::copy(turned.get(), turned.get() + n, expected.get());
            CHECK(vibes::rotate(turned.get(), turned.get() + middle, turned.get() + n) == turned.get() + n - middle);
            std::rotate(expected.get(), expected.get() + middle, expected.get() + n);
            CHECK(same_bits(turned.get(), expected.get(), n));
            T low = key, high = other; // known only at run time
            const auto between = [&](T v) { return low < v && v < high; };
            std::vector<T> kept(n + 1, T{9}), want(kept);
            const auto end = vibes::copy_if(a, e, kept.data(), between) - kept.data();
            CHECK(end == std::copy_if(a, e, want.data(), between) - want.data());
            CHECK(same_bits(kept.data(), want.data(), end) && kept[n] == T{9});
            x.assign(a, e), y = x;
            x.erase(vibes::remove_if(x.begin(), x.end(), between), x.end());
            y.erase(std::remove_if(y.begin(), y.end(), between), y.end());
            CHECK(x.size() == y.size() && same_bits(x.data(), y.data(), x.size()));
            if (n) {
                const std::vector<T> all(a, e);
                const T least = vibes::ranges::min(all), most = vibes::ranges::max(all);
                CHECK(same_bits(&least, &*std::ranges::min_element(all), 1));
                CHECK(same_bits(&most, &*std::ranges::max_element(all), 1));
                const auto both = vibes::ranges::minmax(all);
                const auto real = std::ranges::minmax(all);
                CHECK(same_bits(&both.min, &real.min, 1) && same_bits(&both.max, &real.max, 1));
            }

            const auto merged = [&](auto comp) {
                const auto w = fill(m);
                const auto b = w.get(), f = b + m;
                std::stable_sort(a, e, comp);
                std::stable_sort(b, f, comp);
                std::vector<T> got(n + m + 1, T{9}), want(got);
                CHECK(vibes::merge(a, e, b, f, got.data(), comp) == got.data() + n + m);
                std::merge(a, e, b, f, want.data(), comp);
                CHECK(same_bits(got.data(), want.data(), n + m + 1));
            };
            merged(std::less<>{});
            merged(std::greater<>{});
        }
}

int main() {
    std::mt19937 rng(1);
    counting<float>();
    counting<double>();
    check<std::int8_t>(rng);
    check<std::uint8_t>(rng);
    check<std::int16_t>(rng);
    check<std::uint16_t>(rng);
    check<std::int32_t>(rng);
    check<std::uint32_t>(rng);
    check<std::int64_t>(rng);
    check<std::uint64_t>(rng);
    check<float>(rng);
    check<double>(rng);
}
