// The time of lookups that wait for the one before. Not for shared machines.
#include <vibes/unordered.hpp>
#include "check.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <random>
#include <vector>

// Whether a key is there can be known before its element arrives from memory. So asking
// must take much less time than reading the element, once those don't fit the caches.
template<class K>
void found_without_element() {
    std::mt19937_64 rng(1);
    vibes::unordered_set<K> s;
    std::vector<K> keys;
    while (keys.size() < 1'000'000) {
        const K k = static_cast<K>(rng());
        if (s.insert(k).second) keys.push_back(k);
    }
    std::shuffle(keys.begin(), keys.end(), rng);
    keys.resize(100'000);
    volatile K unknown = 0;
    const K zero = unknown;
    const auto best = [&](auto next) {
        auto least = std::chrono::steady_clock::duration::max();
        for (int i = 0; i < 10; ++i) {
            K last = 0;
            const auto start = std::chrono::steady_clock::now();
            for (const K k : keys) last = next(k ^ (last & zero)); // Always k, but the CPU has to wait for 'last'.
            least = std::min(least, std::chrono::steady_clock::now() - start);
            unknown = last;
        }
        return least;
    };
    const auto asks = best([&](K k) { return static_cast<K>(s.find(k) != s.end()); });
    const auto reads = best([&](K k) { return *s.find(k); });
    CHECK(asks < reads / 3);
}

int main() {
#if VIBES_HASH_AVX512
    found_without_element<std::int32_t>();
    found_without_element<std::int64_t>();
#endif
}
