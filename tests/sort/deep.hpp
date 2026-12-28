#pragma once

#include "check.hpp"
#include <vibes/sort.hpp>

#include <cstddef>
#include <cstdint>
#include <limits>
#include <random>
#include <type_traits>
#include <vector>

#if VIBES_SORT_AVX512
// n keys on which vibes::sort picks a bad pivot until it runs out of depth, for
// 32- and 64-bit keys in ascending order. Its samples come from a fixed seed, so
// their positions are known. Play the sort on tags that name the original places
// and hand out the lowest keys to just enough samples to make them the pivot.
// The keys that are left when the fallback starts are random.
template<class T>
std::vector<T> deep_input(std::size_t n, std::uint64_t seed) {
    using namespace vibes::detail::sorting;
    using tag = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
    using O = order<tag, false>;
    constexpr auto w = O::lanes;
    constexpr tag first_tag = 1000;
    const int depth = 2 * static_cast<int>(std::bit_width(n) - 1) + 4;
    alignas(64) tag buffer[buffer_size<tag>];
    std::vector<tag> tags(n);
    for (std::size_t i = 0; i < n; ++i) tags[i] = first_tag + static_cast<tag>(i);

    std::mt19937_64 rng(seed);
    std::vector<T> keys(n);
    for (auto& x : keys) {
        if constexpr (std::is_floating_point_v<T>) x = static_cast<T>(1000 + (rng() >> 1));
        else x = static_cast<T>(1000 + rng() % (static_cast<std::uint64_t>(std::numeric_limits<T>::max()) - 1000));
    }
    random_bits random;
    auto left = tags.data();
    for (int level = 0; level < depth; ++level) {
        CHECK(n > base_size<T>);
        auto copy = random;
        std::uint64_t pool = 0;
        for (int i = 0; i < 9; ++i) {
            pool = i % 2 ? pool >> 32 : copy();
            const auto at = ((pool & 0xffffffff) * (n / w) >> 32) * w;
            // Two low values decide a median of three, on every level of the tree.
            if (i % 3 == 2 || i >= 6) continue;
            for (std::size_t lane : {0, 1, 3, 4}) {
                if (w == 8 && lane >= 3) continue;
                auto& t = left[at + lane];
                if (t >= first_tag) keys[t - first_tag] = static_cast<T>(level);
                t = static_cast<tag>(level);
            }
        }
        const auto pivot = choose_pivot<O>(left, n, random);
        CHECK(pivot == static_cast<tag>(level));
        const auto front = partition<O>(left, n, pivot, buffer);
        CHECK(front <= 4 * w);
        left += front;
        n -= front;
    }
    return keys;
}
#endif
