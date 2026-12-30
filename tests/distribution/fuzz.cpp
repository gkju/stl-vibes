// distmap against std::map while allocations fail, with few enough keys that the tree
// inside keeps changing between its small form and a real tree.
#include <vibes/distmap.hpp>

#include "../faults.hpp"

#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <random>
#include <string>

#ifndef VIBES_TEST_PART
#define VIBES_TEST_PART 0
#endif

namespace {

unsigned seed = 0;
int step = 0;
#if defined(_MSC_VER) && !defined(__clang__)
#define __PRETTY_FUNCTION__ __FUNCSIG__
#endif
#define CHECK(...) do { if (!(__VA_ARGS__)) { std::printf("%s:%d: %s\n  seed %u, step %d in %s\n", __FILE__, __LINE__, #__VA_ARGS__, seed, step, __PRETTY_FUNCTION__); std::exit(1); } } while (0)

template<int Longs>
struct wide {
    long a[Longs] = {};
    wide() = default;
    explicit wide(int x) { for (long& y : a) y = x; }
    friend bool operator==(const wide&, const wide&) = default;
};

template<class V>
V make_value(unsigned r) {
    if constexpr (std::is_same_v<V, std::string>) return std::string(r % 50, static_cast<char>('a' + r % 26));
    else return static_cast<V>(static_cast<int>(r & 0xffff));
}

template<class K, class V, class Dist>
void run(int steps) {
    using allocator = faults::allocator<std::pair<const K, V>>;
    using Map = vibes::distmap<K, V, Dist, std::less<K>, allocator>;
    {
        std::mt19937 rng(seed);
        Map s(std::less<K>(), allocator(1)), other(std::less<K>(), allocator(static_cast<int>(seed % 2)));
        std::map<K, V> model, other_model;
        const std::size_t most = 1 + rng() % 90;
        const auto any_key = [&]() -> K {
            const unsigned r = rng();
            switch (seed % 4) {
            case 0: return static_cast<K>(r);
            case 1: return static_cast<K>(r % 200);
            case 2: return static_cast<K>(r % 5 ? rng() % 2000 : rng());
            default: return static_cast<K>(r % 6 * 100000 + rng() % 30);
            }
        };
        const auto present_key = [&] {
            const auto m = model.lower_bound(any_key());
            return m == model.end() ? model.begin()->first : m->first;
        };
        const auto same = [&] {
            CHECK(s.inspect().valid() && s.size() == model.size());
            auto it = s.begin();
            for (const auto& [k, v] : model) {
                CHECK(it != s.end());
                const auto r = *it;
                CHECK(r.first == k && r.second == v);
                ++it;
            }
            CHECK(it == s.end());
            for (auto m = model.rbegin(); m != model.rend(); ++m) CHECK((*--it).first == m->first);
        };
        for (step = 0; step < steps; ++step) {
            const K k = !model.empty() && rng() % 2 ? present_key() : any_key();
            const unsigned op = model.size() > most ? 60 + rng() % 40 : rng() % 100;
            const V v = make_value<V>(rng());
            // Changes to the whole map are rare, and only reserve is made to fail.
            if (op >= 92 && rng() % 8) continue;
            const bool may_fail = rng() % 8 == 0 && (op < 92 || op == 96);
            faults::left = may_fail ? static_cast<int>(rng() % 6) : -1;
            try {
                if (op < 25) {
                    const auto r = s.try_emplace(k, v);
                    const auto m = model.try_emplace(k, v);
                    CHECK(r.second == m.second && r.first->first == k);
                } else if (op < 35) {
                    s.insert_or_assign(k, v);
                    model.insert_or_assign(k, v);
                } else if (op < 45) {
                    s[k] = v;
                    model[k] = v;
                } else if (op < 55) { // The new value lies in the map itself.
                    if (model.empty()) continue;
                    const auto from = std::next(model.begin(), static_cast<long>(rng() % model.size()));
                    const auto r = s.try_emplace(k, s.at(from->first));
                    const auto m = model.try_emplace(k, from->second);
                    CHECK(r.second == m.second && r.first->second == m.first->second);
                } else if (op < 80) {
                    CHECK(s.erase(k) == model.erase(k));
                } else if (op < 88) {
                    auto m = model.lower_bound(k);
                    if (m == model.end()) continue;
                    const auto next = s.erase(s.lower_bound(k));
                    m = model.erase(m);
                    CHECK((next == s.end()) == (m == model.end()));
                    if (m != model.end()) CHECK(next->first == m->first && next->second == m->second);
                } else if (op < 92) {
                    const auto low = s.lower_bound(k), high = s.upper_bound(k);
                    const auto mlow = model.lower_bound(k), mhigh = model.upper_bound(k);
                    CHECK((low == s.end()) == (mlow == model.end()) && (high == s.end()) == (mhigh == model.end()));
                    if (mlow != model.end()) CHECK(low->first == mlow->first);
                    if (mhigh != model.end()) CHECK(high->first == mhigh->first);
                    CHECK(s.contains(k) == (mlow != mhigh));
                    const K to = any_key();
                    auto m = mlow;
                    s.for_each(k, to, [&](const K& a, const V& b) { CHECK(a == m->first && b == m->second); ++m; });
                    CHECK(m == (k < to ? model.lower_bound(to) : mlow));
                } else if (op == 92) {
                    const Map copy(s);
                    CHECK(copy == s);
                    s = copy;
                } else if (op == 93) {
                    other = std::move(s);
                    other_model = std::move(model);
                    s.clear();
                    model.clear();
                } else if (op == 94) {
                    s.swap(other);
                    model.swap(other_model);
                } else if (op == 95) {
                    s = other;
                    model = other_model;
                } else if (op == 96) {
                    s.reserve(model.size() * 2 + rng() % 100);
                } else if (op == 97) {
                    const long rest = static_cast<long>(rng() % 5);
                    const auto n = erase_if(s, [&](const K& a, const V&) { return static_cast<long>(a) % 5 == rest; });
                    CHECK(n == std::erase_if(model, [&](const auto& e) { return static_cast<long>(e.first) % 5 == rest; }));
                }
            } catch (const std::bad_alloc&) { CHECK(may_fail); } // Then nothing has changed.
            faults::left = -1;
            CHECK(s.size() == model.size());
            if (step % 17 == 0 || may_fail) same();
        }
        same();
    }
    CHECK(faults::live[0] == 0 && faults::live[1] == 0);
}

template<class K, class V>
void every_distribution(int steps) {
    run<K, V, vibes::dist::uniform<>>(steps);
    run<K, V, vibes::dist::quantiles<>>(steps);
    if constexpr (!std::is_floating_point_v<K>) run<K, V, vibes::dist::dense<>>(steps);
}

} // namespace

int main(int argc, char** argv) {
    const unsigned seeds = argc > 1 ? static_cast<unsigned>(std::atoi(argv[1])) : 40;
    for (seed = 0; seed < seeds; ++seed) {
        if constexpr (VIBES_TEST_PART == 0) {
            every_distribution<int, int>(3000);
            every_distribution<unsigned long long, std::string>(3000);
        } else if constexpr (VIBES_TEST_PART == 1) {
            every_distribution<int, wide<13>>(3000);
            every_distribution<long, wide<80>>(1500);
        } else {
            every_distribution<double, std::string>(3000);
            every_distribution<short, char>(3000);
            every_distribution<unsigned char, std::string>(2000);
        }
    }
    std::puts("ok");
}
