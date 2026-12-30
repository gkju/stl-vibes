// remove, unique and partition in place at every length around one to four vectors, above all when nothing
// changes, or only the first or last element does. The neighbours of the range must stay as they are.
#include <vibes/algorithm.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <vector>

#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            std::printf("%s:%d: %s, %zu elements, pattern %d\n", __FILE__, __LINE__, #__VA_ARGS__, n, pattern); \
            std::exit(1); \
        } \
    } while (0)

constexpr std::size_t around = 70; // More than one vector of bytes.

template<class T>
void test() {
    std::mt19937 random(7);
    for (std::size_t n = 0; n <= 270; ++n) for (int pattern = 0; pattern < 9; ++pattern) {
        // Neighbours differ, and none is 1 or 3.
        std::vector<T> v(n + 2 * around);
        for (std::size_t i = 0; i < v.size(); ++i) v[i] = static_cast<T>(5 + i % 100);
        T* const a = v.data() + around;
        const auto put = [&](std::size_t i) { // An element for remove, and one like the last for unique.
            if (pattern & 1) a[i] = static_cast<T>(1);
            else if (i) a[i] = a[i - 1];
        };
        if (n) switch (pattern / 2) {
        case 0: break; // Nothing changes, except that pattern 1 has one element for remove in any place.
        case 1: put(n > 1 ? 1 : 0); break;
        case 2: put(n - 1); break;
        case 3: for (std::size_t i = 0; i < n; ++i) if (random() % 4 == 0) put(i); break;
        case 4: std::fill(a, a + n, static_cast<T>(1)); break;
        }
        if (n && pattern == 1) a[random() % n] = static_cast<T>(1);

        const auto same_as = [&](auto ours, auto theirs) {
            auto got = v, want = v;
            T* const b = got.data() + around;
            T* const c = want.data() + around;
            const auto end = ours(b, b + n) - b;
            CHECK(end == theirs(c, c + n) - c);
            CHECK(std::equal(got.begin(), got.begin() + static_cast<std::ptrdiff_t>(around) + end, want.begin()));
            CHECK(std::equal(got.end() - static_cast<std::ptrdiff_t>(around), got.end(), v.end() - static_cast<std::ptrdiff_t>(around)));
        };
        const T one = static_cast<T>(1);
        const auto small = [](T x) { return x < static_cast<T>(3); };
        const auto large = [](T x) { return !(x < static_cast<T>(3)); };
        same_as([&](T* x, T* y) { return vibes::remove(x, y, one); }, [&](T* x, T* y) { return std::remove(x, y, one); });
        same_as([&](T* x, T* y) { return vibes::remove_if(x, y, small); }, [&](T* x, T* y) { return std::remove_if(x, y, small); });
        same_as([&](T* x, T* y) { return vibes::remove_if(x, y, vibes::less_than<T>{static_cast<T>(3)}); }, [&](T* x, T* y) { return std::remove_if(x, y, small); });
        same_as([](T* x, T* y) { return vibes::unique(x, y); }, [](T* x, T* y) { return std::unique(x, y); });
        same_as([&](T* x, T* y) { return vibes::stable_partition(x, y, large); }, [&](T* x, T* y) { return std::stable_partition(x, y, large); });

        auto parts = v;
        T* const b = parts.data() + around;
        T* const middle = vibes::partition(b, b + n, large);
        CHECK(std::all_of(b, middle, large) && std::none_of(middle, b + n, large));
        std::sort(b, b + n);
        auto sorted = v;
        std::sort(sorted.begin() + static_cast<std::ptrdiff_t>(around), sorted.end() - static_cast<std::ptrdiff_t>(around));
        CHECK(parts == sorted);
    }
}

int main() {
    test<std::int8_t>();
    test<std::uint8_t>();
    test<std::int16_t>();
    test<std::uint16_t>();
    test<std::int32_t>();
    test<std::uint32_t>();
    test<std::int64_t>();
    test<std::uint64_t>();
    test<float>();
    test<double>();
}
