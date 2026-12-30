#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>
#include <vibes/fast_unordered.hpp>
#include <vibes/map.hpp>
#include <vibes/set.hpp>
#include <vibes/unordered.hpp>

#include "../ordered/unsorted.hpp"
#include "../sequence/check.hpp"
#include <algorithm>
#include <array>
#include <limits>
#include <random>
#include <set>
#include <span>
#include <string>
#include <vector>

template<class Table, class K>
void exercise() {
    Table table;
    std::vector<K> queries;
    auto verify = [&] {
        std::size_t n = 0;
        for (auto k : queries) n += table.contains(k);
        if constexpr (requires { table.count_present(queries); }) {
            CHECK(table.count_present(queries) == n);
            for (std::size_t i = 0; i <= 33 && i <= queries.size(); ++i) {
                auto part = std::span<const K>(queries).first(i);
                CHECK(table.count_present(part) == static_cast<std::size_t>(std::count_if(part.begin(), part.end(),
                    [&](auto q) { return table.find(q) != table.end(); })));
            }
        }
    };
    constexpr K lo = std::numeric_limits<K>::lowest(), hi = std::numeric_limits<K>::max();
    queries = {hi, lo, hi, 0, 0};
    for (int i = 0; i < 2048; ++i) queries.push_back(static_cast<K>(i));
    std::mt19937 rng(37);
    std::shuffle(queries.begin(), queries.end(), rng);
    verify();
    for (K k : queries) {
        CHECK(!table.contains(k));
        if constexpr (requires { table.try_emplace(k, k); }) table.try_emplace(k, k);
        else table.insert(k);
        CHECK(table.contains(k));
        CHECK(table.find(k) != table.end());
        if constexpr (requires { table.at(k); }) CHECK(table.at(k) == k);
        table.erase(k);
        CHECK(!table.contains(k) && table.find(k) == table.end());
    }
    for (int i = 0; i < 2048; i += 2) {
        const auto k = static_cast<K>(i);
        if constexpr (requires { table.try_emplace(k, k); }) table.try_emplace(k, k);
        else table.insert(k);
        if (i == 28 || i == 60 || i == 62) verify();
    }
    CHECK(!table.contains(hi));
    if constexpr (requires { table.try_emplace(hi, hi); }) table.try_emplace(hi, hi);
    else table.insert(hi);
    verify();
    for (auto k : queries) {
        bool expected = (k == hi || (k < 2048 && k >= 0 && k % 2 == 0));
        CHECK(table.contains(k) == expected);
        CHECK((table.find(k) != table.end()) == expected);
        if constexpr (requires { table.at(k); }) {
            if (expected) CHECK(table.at(k) == k);
        }
    }
    for (int i = 0; i < 2048; i += 6) table.erase(static_cast<K>(i));
    table.erase(hi);
    CHECK(!table.contains(hi));
    verify();
}

// Leaves with up to 63 keys in any order, and no iterators.
template<class Table, class K>
void unsorted_leaves() {
    Table table;
    std::set<K> model;
    std::mt19937_64 rng(5);
    std::vector<K> queries;
    for (int step = 0; step < 6000; ++step) {
        const K k = static_cast<K>(rng() % 5000);
        if (rng() % 3) {
            if constexpr (requires { table.try_emplace(k, 1); }) table.try_emplace(k, 1);
            else table.insert(k);
            model.insert(k);
        } else {
            table.erase(k);
            model.erase(k);
        }
        queries.push_back(static_cast<K>(rng() % 5000));
        if (step % 97) continue;
        std::size_t n = 0;
        for (K q : queries) {
            CHECK(table.contains(q) == model.contains(q));
            n += model.contains(q);
        }
        CHECK(table.count_present(queries) == n);
    }
}

struct collide {
    std::size_t operator()(int) const noexcept { return 0; }
};

// A sparse index still exercises the large-table path. Force overflows
// and repeat keys across the ends of the prefetch window.
void batched_hash_lookup() {
    struct counted_collision {
        std::size_t* calls;
        std::size_t operator()(int) const noexcept {
            ++*calls;
            return 0;
        }
    };
    std::size_t calls = 0;
    vibes::unordered_map<int, int, counted_collision> t(0, counted_collision{&calls});
    t.reserve(200000);
    for (int k = 0; k < 48; ++k) t.try_emplace(k, k);
    for (int k = 0; k < 48; k += 3) t.erase(k);
    std::array<int, 132> keys{};
    for (int i = 0; i < 132; ++i) keys[i] = i % 53;
    std::size_t hits = 0;
    for (std::size_t n = 0; n < keys.size(); ++n) {
        calls = 0;
        CHECK(t.count_present(std::span<const int>(keys).subspan(1, n)) == hits);
        CHECK(calls == n);
        if (n + 1 < keys.size()) {
            const int key = keys[n + 1];
            hits += key < 48 && key % 3 != 0;
        }
    }
}

int main() {
    batched_hash_lookup();
    exercise<vibes::fastset<std::uint32_t>, std::uint32_t>();
    exercise<vibes::fastmap<std::uint64_t, std::uint64_t>, std::uint64_t>();
    unsorted_leaves<unsorted_set<std::uint32_t>, std::uint32_t>();
    unsorted_leaves<vibes::fastwritemap<long long, int, std::greater<>>, long long>();
    exercise<vibes::set<int, std::greater<int>>, int>();
    exercise<vibes::map<long long, long long, std::greater<>>, long long>();
    exercise<vibes::fast_unordered_set<int, collide>, int>();
    exercise<vibes::unordered_set<std::uint64_t>, std::uint64_t>();
    exercise<vibes::fast_unordered_map<int, int, collide>, int>();
    exercise<vibes::unordered_map<int, int, collide>, int>();
    vibes::set<float> floats{-0.0f};
    CHECK(floats.contains(+0.0f));
    std::array<float, 17> zeros{};
    CHECK(floats.count_present(zeros) == zeros.size());
    vibes::fastset<std::string> strings{"test", "yes"};
    std::array<std::string, 4> probes{"yes", "no", "test", "test"};
    CHECK(strings.count_present(probes) == 3);
    const vibes::unordered_set<std::string> tagged{"test", "yes"};
    CHECK(tagged.count_present(probes) == 3);
}
