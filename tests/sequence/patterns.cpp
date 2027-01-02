// Random, few, equal, sorted and nearly sorted values. Outputs have exactly the room
// they need, so that the address sanitizer sees a store that goes too far.
#include <vibes/algorithm.hpp>
#include <vibes/sort.hpp>
#include "check.hpp"
#include "sizes.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <functional>
#include <limits>
#include <memory>
#include <random>
#include <vector>

enum class pattern { random, few, equal, sorted, reversed, nearly_sorted, close_to_sorted, rise_and_fall };

template<class T>
std::vector<T> values(pattern p, std::size_t n, std::mt19937_64& rng) {
    std::vector<T> v(n);
    for (T& x : v) {
        const auto r = rng();
        x = p == pattern::few ? static_cast<T>(r % 4) : p == pattern::equal ? T(7) : static_cast<T>(static_cast<std::int64_t>(r));
        if (p == pattern::random && r % 61 == 0) x = std::numeric_limits<T>::max();
        if (p == pattern::random && r % 67 == 0) x = std::numeric_limits<T>::lowest();
        if constexpr (std::is_floating_point_v<T>) if (r % 31 == 0) x = -T(0);
    }
    if (p >= pattern::sorted) std::sort(v.begin(), v.end());
    if (p == pattern::reversed) std::reverse(v.begin(), v.end());
    if (p == pattern::rise_and_fall) std::reverse(v.begin() + static_cast<std::ptrdiff_t>(n / 2), v.end());
    if (p == pattern::nearly_sorted && n) for (std::size_t i = 0; i <= n / 50; ++i) std::swap(v[rng() % n], v[rng() % n]);
    if (p == pattern::close_to_sorted) for (std::size_t i = 0; i + 4 <= n; i += 4) std::shuffle(v.data() + i, v.data() + i + 4, rng);
    return v;
}

// The same values with the same bits, in any order. A lost -0.0 counts.
template<class T>
std::vector<T> all_bits(std::vector<T> v) {
    std::sort(v.begin(), v.end(), [](T x, T y) {
        if constexpr (std::is_floating_point_v<T>) return x < y || (x == y && std::signbit(x) > std::signbit(y));
        else return x < y;
    });
    return v;
}
template<class T>
bool same_bits(const std::vector<T>& a, const std::vector<T>& b) {
    return a.size() == b.size() && (a.empty() || std::memcmp(a.data(), b.data(), a.size() * sizeof(T)) == 0);
}

template<class T, class Run>
void exact_output(const std::vector<T>& want, Run run) {
    const std::unique_ptr<T[]> out(new T[want.size()]);
    T* end = run(out.get());
    CHECK(static_cast<std::size_t>(end - out.get()) == want.size());
    CHECK(same_bits(want, std::vector<T>(out.get(), end)));
}

template<class T, class Pred>
void filters(const std::vector<T>& v, Pred pred) {
    std::vector<T> yes, no;
    for (const T x : v) (pred(x) ? yes : no).push_back(x);
    const T *a = v.data(), *b = a + v.size();
    exact_output(yes, [&](T* out) { return vibes::copy_if(a, b, out, pred); });
    exact_output(no, [&](T* out) { return vibes::remove_copy_if(a, b, out, pred); });
    auto w = v;
    w.erase(vibes::remove_if(w.begin(), w.end(), pred), w.end());
    CHECK(same_bits(w, no));
    w = v;
    const auto middle = vibes::partition(w.begin(), w.end(), pred);
    CHECK(static_cast<std::size_t>(middle - w.begin()) == yes.size());
    CHECK(std::all_of(w.begin(), middle, pred) && std::none_of(middle, w.end(), pred));
    CHECK(same_bits(all_bits(w), all_bits(v)));
}

template<class T, class Compare>
void orders(const std::vector<T>& v, Compare comp, std::mt19937_64& rng) {
    auto want = v, w = v;
    std::sort(want.begin(), want.end(), comp);
    vibes::sort(w.begin(), w.end(), comp);
    CHECK(w == want && same_bits(all_bits(w), all_bits(v)));
    if (v.empty()) return;
    for (const std::size_t at : {std::size_t{0}, rng() % v.size(), v.size() / 2, v.size() - 1}) {
        w = v;
        const auto nth = w.begin() + static_cast<std::ptrdiff_t>(at);
        vibes::nth_element(w.begin(), nth, w.end(), comp);
        CHECK(*nth == want[at]);
        CHECK(std::none_of(w.begin(), nth, [&](T x) { return comp(*nth, x); }));
        CHECK(std::none_of(nth, w.end(), [&](T x) { return comp(x, *nth); }));
        CHECK(same_bits(all_bits(w), all_bits(v)));
    }
    CHECK(vibes::min_element(v.begin(), v.end(), comp) == std::min_element(v.begin(), v.end(), comp));
    CHECK(vibes::max_element(v.begin(), v.end(), comp) == std::max_element(v.begin(), v.end(), comp));
    CHECK(vibes::minmax_element(v.begin(), v.end(), comp) == std::minmax_element(v.begin(), v.end(), comp));
    CHECK(vibes::is_sorted_until(v.begin(), v.end(), comp) == std::is_sorted_until(v.begin(), v.end(), comp));
}

template<class T>
void all() {
    std::mt19937_64 rng(11);
    auto sizes = test_sizes<T>();
    for (int n : {1026, 1027, 1028, 1029, 1030, 20011}) sizes.push_back(n); // Some filters start at 1000. Every remainder.
    for (const auto p : {pattern::random, pattern::few, pattern::equal, pattern::sorted, pattern::reversed, pattern::nearly_sorted, pattern::close_to_sorted, pattern::rise_and_fall})
        for (const int n : sizes) {
            const auto v = values<T>(p, static_cast<std::size_t>(n), rng);
            const T key = v.empty() ? T(1) : v[rng() % v.size()];
            filters(v, vibes::less_than<T>{key});
            filters(v, vibes::equal_to<T>{key});
            filters(v, [key](T x) { return x < key; });
            orders(v, std::less<>(), rng);
            orders(v, std::greater<>(), rng);
            auto once = v;
            once.erase(std::unique(once.begin(), once.end()), once.end());
            exact_output(once, [&](T* out) { return vibes::unique_copy(v.data(), v.data() + v.size(), out); });
            auto w = v;
            w.erase(vibes::unique(w.begin(), w.end()), w.end());
            CHECK(same_bits(w, once));
            w = v;
            auto other = v;
            vibes::replace_if(w.begin(), w.end(), vibes::less_than<T>{key}, T(3));
            std::replace_if(other.begin(), other.end(), [key](T x) { return x < key; }, T(3));
            CHECK(same_bits(w, other));
            if (std::is_sorted(v.begin(), v.end())) for (const T k : {key, T(7), std::numeric_limits<T>::max(), std::numeric_limits<T>::lowest()})
                CHECK(vibes::equal_range(v.begin(), v.end(), k) == std::equal_range(v.begin(), v.end(), k));
            if (p == pattern::reversed)
                CHECK(vibes::equal_range(v.begin(), v.end(), key, std::greater<>()) == std::equal_range(v.begin(), v.end(), key, std::greater<>()));
            CHECK(vibes::adjacent_find(v.begin(), v.end()) == std::adjacent_find(v.begin(), v.end()));
        }
}

// The order means nothing with NaN, but no value may get lost. std::sort may read outside
// the range then, so only sizes that never reach it.
template<class T>
void with_nan() {
#if VIBES_NARROW == 32
    std::mt19937_64 rng(12);
    const auto bits = [](const std::vector<T>& v) {
        using word = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
        std::vector<word> w(v.size());
        std::memcpy(w.data(), v.data(), v.size() * sizeof(T));
        std::sort(w.begin(), w.end());
        return w;
    };
    for (std::size_t n = 1; n <= 256 / sizeof(T); ++n)
        for (int round = 0; round < 50; ++round) {
            auto v = values<T>(pattern::random, n, rng);
            for (T& x : v) if (rng() % 4 == 0) x = std::numeric_limits<T>::quiet_NaN();
            for (T& x : v) if (rng() % 16 == 0) x = std::numeric_limits<T>::infinity();
            const auto want = bits(v);
            vibes::sort(v.begin(), v.end());
            CHECK(bits(v) == want);
            vibes::sort(v.begin(), v.end(), std::greater<>());
            CHECK(bits(v) == want);
        }
#endif
}

int main() {
    with_nan<float>();
    with_nan<double>();
    all<std::int8_t>();
    all<std::uint16_t>();
    all<int>();
    all<unsigned>();
    all<std::int64_t>();
    all<std::uint64_t>();
    all<float>();
    all<double>();
}
