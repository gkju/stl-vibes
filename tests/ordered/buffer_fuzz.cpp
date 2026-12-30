// fastbuffermap against std::map where it is easiest to get wrong: small, often emptied
// while changes wait, and with allocations that fail.
#include <vibes/fastbuffer.hpp>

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

template<class V>
V make_value(unsigned r) {
    if constexpr (std::is_same_v<V, std::string>) return std::string(r % 50, static_cast<char>('a' + r % 26));
    else return static_cast<V>(r);
}

template<class Map, class Model>
void same(const Map& s, const Model& model) {
    CHECK(s.size() == model.size());
    auto m = model.begin();
    s.for_each([&](const auto& k, const auto& v) { CHECK(m != model.end() && k == m->first && v == m->second); ++m; });
    CHECK(m == model.end());
}

// From empty to a few leaves and back. A call that runs out of memory changes nothing.
template<class K, class V>
void out_of_memory(int steps) {
    {
        std::mt19937 rng(seed);
        vibes::fastbuffermap<K, V, std::less<K>, faults::allocator<std::pair<const K, V>>> s, other;
        std::map<K, V> model, other_model;
        const unsigned most = 1 + rng() % (seed % 3 ? 90 : 700);
        const auto any_key = [&] { return static_cast<K>(rng() % (3 * most)); };
        const auto present_key = [&] {
            const auto m = model.lower_bound(any_key());
            return m == model.end() ? model.begin()->first : m->first;
        };
        bool growing = true;
        for (step = 0; step < steps; ++step) {
            if (model.size() >= most) growing = false;
            if (model.empty()) growing = true;
            const K k = !model.empty() && rng() % 2 ? present_key() : any_key();
            const unsigned op = rng() % 100;
            const V v = make_value<V>(rng());
            const bool rare = rng() % 4 == 0;
            const bool may_fail = rng() % 5 == 0 && op != 93 && op != 94;
            faults::left = may_fail ? static_cast<int>(rng() % 4) : -1;
            try {
                if (op < (growing ? 60 : 15)) {
                    s.only_insert(k, v);
                    model.try_emplace(k, v);
                } else if (op < (growing ? 70 : 55)) {
                    s.only_erase(k);
                    model.erase(k);
                } else if (op < (growing ? 74 : 80)) {
                    const bool erased = s.erase(k);
                    CHECK(erased == (model.erase(k) != 0));
                } else if (op < 84) {
                    const bool added = s.try_emplace(k, v);
                    CHECK(added == model.try_emplace(k, v).second);
                } else if (op < 88) {
                    s.insert_or_assign(k, v);
                    model.insert_or_assign(k, v);
                } else if (op < 92) {
                    CHECK(s.contains(k) == model.contains(k));
                    CHECK(bool(s.find(k)) == model.contains(k));
                } else if (op == 93 && rare) {
                    s.swap(other);
                    model.swap(other_model);
                } else if (op == 94 && rare) {
                    s = std::move(other);
                    model = std::move(other_model);
                    other.clear();
                    other_model.clear();
                } else if (op == 95 && rare) {
                    s = other;
                    model = other_model;
                } else if (op == 96 && rare) {
                    same(s, model);
                }
            } catch (const std::bad_alloc&) {
                CHECK(may_fail);
                faults::left = -1;
                if (op == 95) { // A copy that fails leaves any contents behind.
                    s = other;
                    model = other_model;
                }
            }
            faults::left = -1;
            if (may_fail && rng() % 4 == 0) same(s, model);
        }
        same(s, model);
    }
    CHECK(faults::live[0] == 0);
}

// Waves of insertions and erasures, down to nothing and up again.
template<class K, class V>
void emptied(int steps) {
    std::mt19937 rng(seed);
    vibes::fastbuffermap<K, V> s, other;
    std::map<K, V> model, other_model;
    const int range = 1 << (3 + seed % 12);
    for (step = 0; step < steps; ++step) {
        const bool draining = step / (range * 2 + 50) % 2 != 0;
        const K k = static_cast<K>(rng() % static_cast<unsigned>(range));
        const V v = make_value<V>(rng());
        const unsigned op = rng() % 100;
        const bool rare = rng() % 20 == 0;
        if (draining && !model.empty() && op < 85) {
            auto m = model.lower_bound(k);
            if (m == model.end()) m = model.begin();
            if (op < 60) CHECK(s.erase(m->first));
            else s.only_erase(m->first);
            model.erase(m);
        }
        else if (op < 45) s.only_insert(k, v), model.try_emplace(k, v);
        else if (op < 60) s.only_erase(k), model.erase(k);
        else if (op < 70) CHECK(s.try_emplace(k, v) == model.try_emplace(k, v).second);
        else if (op < 78) CHECK(s.erase(k) == (model.erase(k) != 0));
        else if (op < 84) s.insert_or_assign(k, v), model.insert_or_assign(k, v);
        else if (op < 90) CHECK(s.contains(k) == model.contains(k));
        else if (op < 95) CHECK(bool(s.find(k)) == model.contains(k));
        else if (!rare) continue;
        else if (op == 95) s.swap(other), model.swap(other_model);
        else if (op == 96) {
            other = std::move(s);
            other_model = std::move(model);
            s.clear();
            model.clear();
        }
        else if (op == 97) other = s, other_model = model;
        else if (op == 98) s.clear(), model.clear();
        else same(s, model);
    }
    same(s, model);
}

} // namespace

int main(int argc, char** argv) {
    const unsigned seeds = argc > 1 ? static_cast<unsigned>(std::atoi(argv[1])) : VIBES_TEST_PART == 0 ? 150 : 48;
    for (seed = 0; seed < seeds; ++seed) {
        if constexpr (VIBES_TEST_PART == 0) {
            out_of_memory<int, int>(4000);
            out_of_memory<unsigned long long, std::string>(3000);
            out_of_memory<double, std::string>(2000);
        } else {
            emptied<int, int>(60000);
            emptied<unsigned long long, std::string>(60000);
        }
    }
    std::puts("ok");
}
