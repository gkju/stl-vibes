// fastwriteset and fastwritemap against std::set and std::map. Walks are rare here, so
// that leaves stay out of order for a long time.
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>

#include "arguments.hpp"

#include <functional>
#include <map>
#include <memory>
#include <random>
#include <set>
#include <thread>
#include <vector>

namespace {

template<class V>
V make_value(std::uint64_t r) {
    if constexpr (std::is_same_v<V, std::string>) return std::to_string(r) + (r % 2 ? " and more than fits in place" : "");
    else if constexpr (std::is_same_v<V, large_key>) return {static_cast<std::int64_t>(r), 1, 2, 3, static_cast<std::int64_t>(r % 100)};
    else if constexpr (std::is_same_v<V, std::unique_ptr<int>>) return std::make_unique<int>(static_cast<int>(r));
    else return static_cast<V>(r);
}
bool alike(const auto& a, const auto& b) { return a == b; }
bool alike(const std::unique_ptr<int>& a, const std::unique_ptr<int>& b) { return *a == *b; }

// Every value must stay with its key, however the leaves are sorted.
template<class K, class V, class C = std::less<K>>
void maps(std::uint64_t seed, int steps = 120000) {
    vibes::fastwritemap<K, V, C> f;
    std::map<K, V, C> model;
    std::mt19937_64 rng(seed);
    const auto random_key = [&] { return rng() % 4 ? make_key<K>(rng()) : static_cast<K>(rng() % 100000); };
    const auto walk = [&] {
        check_tree(f);
        auto m = model.begin();
        f.for_each([&](const K& k, const V& v) { CHECK(m != model.end() && k == m->first && alike(v, m->second)); ++m; });
        CHECK(m == model.end() && f.size() == model.size());
        check_tree(f);
    };
    for (int step = 0; step < steps; ++step) {
        const bool growing = step / (steps / 8 + 1) % 2 == 0;
        const int op = static_cast<int>(rng() % 100);
        const K k = random_key();
        const std::uint64_t r = rng();
        if (op < (growing ? 60 : 15)) CHECK(f.try_emplace(k, make_value<V>(r)) == model.try_emplace(k, make_value<V>(r)).second);
        else if (op < (growing ? 65 : 18)) CHECK(f.insert_or_assign(k, make_value<V>(r)) == model.insert_or_assign(k, make_value<V>(r)).second);
        else if (op < 80) {
            K gone = k;
            if (const auto m = model.lower_bound(k); m != model.end() && r % 4) gone = m->first;
            CHECK(f.erase(gone) == (model.erase(gone) != 0));
        } else if (op < 99 || r % 16) {
            const auto m = model.find(k);
            const auto v = f.find(k);
            CHECK((v == nullptr) == (m == model.end()) && f.contains(k) == bool(v) && (!v || alike(*v, m->second)));
        } else {
            const auto m = model.lower_bound(k), n = model.upper_bound(k);
            if (const auto e = f.lower_bound(k)) CHECK(m != model.end() && *e.key == m->first && alike(*e.value, m->second));
            else CHECK(m == model.end());
            if (const auto e = f.upper_bound(k)) CHECK(n != model.end() && *e.key == n->first && alike(*e.value, n->second));
            else CHECK(n == model.end());
        }
        if (step % 1009 == 0) check_tree(f);
        if (step % 9973 == 0) walk();
    }
    walk();
    if constexpr (std::is_copy_constructible_v<V>) {
        for (int i = 0; i < 1000; ++i) f.insert_or_assign(random_key(), make_value<V>(1));
        const auto copy = f;
        check_tree(copy);
        CHECK(copy == f);
        f.clear();
        for (const auto& [k, v] : model) f.try_emplace(k, v);
        walk();
    }
    int turn = 0;
    const std::size_t before = model.size();
    CHECK(erase_if(f, [&](const K&, const V&) { return turn++ % 3 != 0; }) == before - (before + 2) / 3);
    turn = 0;
    for (auto m = model.begin(); m != model.end();) m = turn++ % 3 != 0 ? model.erase(m) : std::next(m);
    walk();
}

template<class K, class C = std::less<K>>
void sets(std::uint64_t seed) {
    std::mt19937_64 rng(seed);
    for (int order = 0; order < 4; ++order) for (int n : {1, 2, 31, 63, 64, 65, 1000, 30000}) {
        vibes::fastwriteset<K, C> f;
        std::set<K, C> model;
        for (int i = 0; i < n; ++i) {
            const K k = order == 0 ? static_cast<K>(i) : order == 1 ? static_cast<K>(n - i) : order == 2 ? static_cast<K>(rng()) : make_key<K>(rng());
            CHECK(f.insert(k) == model.insert(k).second);
        }
        check_tree(f);
        CHECK(*f.first() == *model.begin() && *f.last() == *model.rbegin());
        f.sort_leaves();
        check_tree(f);
        std::vector<K> all;
        f.for_each([&](K k) { all.push_back(k); });
        CHECK(std::equal(all.begin(), all.end(), model.begin(), model.end()));
        // Out in random order, down to nothing.
        std::shuffle(all.begin(), all.end(), rng);
        for (std::size_t i = 0; i < all.size(); ++i) {
            CHECK(f.erase(all[i]) && !f.erase(all[i]));
            if (i % 499 == 0) check_tree(f);
        }
        CHECK(f.empty() && !f.first() && !f.contains(all[0]));
        CHECK(f.insert(all[0]) && f.size() == 1);
    }
}

// Reads from several threads are fine once the leaves are sorted.
void threads() {
    vibes::fastwriteset<int> s;
    std::mt19937 rng(1);
    for (int i = 0; i < 50000; ++i) s.insert(static_cast<int>(rng() % 100000));
#if VIBES_BMINUS_AVX512
    s.sort_leaves();
#endif
    std::vector<std::thread> readers;
    for (int t = 0; t < 4; ++t) readers.emplace_back([&s, t] {
        int before = -1;
        std::size_t n = 0;
        s.for_each([&](int k) { CHECK(before < k); before = k; ++n; });
        CHECK(n == s.size() && *s.first() <= *s.lower_bound(1000 * t));
    });
    for (auto& t : readers) t.join();
}

} // namespace

int main() {
    if constexpr (in_part(0)) {
        maps<std::int32_t, std::int32_t>(1);
        maps<std::uint32_t, float, std::greater<>>(2);
        maps<std::int32_t, std::uint64_t>(3);
        maps<std::int32_t, char>(4);
    }
    if constexpr (in_part(1)) {
        maps<std::uint64_t, double>(5);
        maps<std::int64_t, std::int64_t, std::greater<std::int64_t>>(6);
        maps<std::uint64_t, large_key>(7);
        maps<std::uint64_t, std::string>(8);
    }
    if constexpr (in_part(2)) {
        maps<float, int>(9);
        maps<double, std::uint64_t, std::greater<>>(10);
        maps<float, std::string>(11);
        maps<int, std::unique_ptr<int>>(12);
        maps<short, int>(13);
    }
    if constexpr (in_part(3)) {
#if VIBES_BMINUS_AVX512
        sets<std::int32_t>(1);
        sets<std::uint32_t, std::greater<>>(2);
        sets<std::int64_t>(3);
        sets<std::uint64_t, std::greater<std::uint64_t>>(4);
        sets<float>(5);
        sets<double, std::greater<>>(6);
#endif
        found_keys_as_arguments<vibes::fastwriteset<std::uint32_t>>(1);
        found_keys_as_arguments<vibes::fastwriteset<double, std::greater<>>>(2);
        found_keys_as_arguments<vibes::fastfastset<std::int64_t>>(3);
        found_values_as_arguments<vibes::fastwritemap>();
        found_values_as_arguments<vibes::fastfastmap<std::uint32_t, std::uint32_t>>(1, [](std::uint64_t r) { return static_cast<std::uint32_t>(r); });
        threads();
    }
}
