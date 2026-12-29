// growset and growmap against std::map, with keys in many patterns.
#include <vibes/grow.hpp>

#include "../faults.hpp"
#include "check.hpp"

#include <array>
#include <limits>
#include <map>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <vector>

namespace {

using engine = std::mt19937_64;

struct edge {
    int a, b;
    friend auto operator<=>(const edge&, const edge&) = default;
};
struct triangle {
    int a, b, c;
    friend auto operator<=>(const triangle&, const triangle&) = default;
};
struct arc { // Can only be made from its numbers.
    arc(int x, int y) : a(x), b(y) {}
    int a, b;
    friend bool operator==(const arc&, const arc&) = default;
};
enum class color : unsigned char { red, green, blue };

template<class V>
V value(engine& r) {
    if constexpr (std::is_same_v<V, std::string>) return std::to_string(r() % 1'000'000'000'000);
    else return static_cast<V>(r() % 1000);
}

template<class M, class S>
void same(const M& m, const S& s) {
    CHECK(m.size() == s.size() && m.empty() == s.empty());
    std::size_t walked = 0, called = 0;
    for (auto&& [k, v] : m) {
        ++walked;
        CHECK(s.at(k) == v);
    }
    m.for_each([&](const auto& k, const auto& v) {
        ++called;
        CHECK(s.at(k) == v);
    });
    CHECK(walked == s.size() && called == s.size());
}

template<class K, class V, class Next>
void maps(Next next, int most, int rounds = 12) {
    for (int round = 0; round < rounds; ++round) {
        engine r(static_cast<std::uint64_t>(round));
        vibes::growmap<K, V> m;
        vibes::growset<K> set;
        std::map<K, V> s;
        if (round % 4 == 1) m.reserve(r() % static_cast<std::size_t>(most));
        auto kept = m.end();
        for (int i = static_cast<int>(r() % static_cast<std::uint64_t>(most)); i > 0; --i) {
            const K k = next(r);
            switch (r() % 8) {
            case 0: case 1: case 2: {
                const V v = value<V>(r);
                const auto a = m.try_emplace(k, v);
                const auto b = s.try_emplace(k, v);
                CHECK(a.second == b.second && a.first->first == k && a.first->second == b.first->second);
                CHECK(set.insert(k).second == b.second);
                break;
            }
            case 3: {
                const V v = value<V>(r);
                CHECK(m.insert_or_assign(k, v).second == s.insert_or_assign(k, v).second);
                set.insert(k);
                break;
            }
            case 4: // The argument is an element that may move.
                if (!s.empty()) {
                    auto j = s.lower_bound(k);
                    if (j == s.end()) --j;
                    const V v = j->second;
                    m.try_emplace(k, m.at(j->first));
                    s.try_emplace(k, v);
                    set.insert(k);
                }
                break;
            case 5: { // An iterator finds its element again however the table has grown.
                if (kept != m.end()) CHECK(kept->second == s.at(kept->first));
                kept = m.find(k);
                break;
            }
            default: {
                const auto it = m.find(k);
                const auto j = s.find(k);
                CHECK((it == m.end()) == (j == s.end()) && m.contains(k) == (j != s.end()) && set.contains(k) == (j != s.end()) && m.count(k) == s.count(k));
                CHECK(static_cast<bool>(m.get(k)) == (j != s.end()));
                if (j != s.end()) CHECK(it->first == k && it->second == j->second && *m.get(k) == j->second && m.at(k) == j->second);
            }
            }
            if (r() % 20000 == 0) {
                m.clear();
                set.clear();
                s.clear();
                kept = m.end();
            }
        }
        same(m, s);
        CHECK(set.size() == s.size());
        for (const K& k : set) CHECK(s.contains(k));
        vibes::growmap<K, V> copy = m;
        CHECK(copy == m);
        same(copy, s);
        vibes::growmap<K, V> moved = std::move(copy);
        same(moved, s);
        CHECK(copy.empty() && copy.find(next(r)) == copy.end());
        copy.try_emplace(next(r), value<V>(r));
        CHECK(copy.size() == 1);
        swap(copy, moved);
        same(copy, s);
        moved = copy;
        same(moved, s);
    }
}

// Not one key more, and none less, whatever the memory does.
void failures() {
    using map = vibes::growmap<int, std::string, faults::allocator<std::pair<const int, std::string>>>;
    for (int seed = 0; seed < 400; ++seed) {
        engine r(static_cast<std::uint64_t>(seed));
        {
            map m(faults::allocator<int>(0)), o(faults::allocator<int>(1));
            std::map<int, std::string> s;
            for (int i = static_cast<int>(r() % 3000); i >= 0; --i) {
                const int k = static_cast<int>(r() % 5000);
                faults::left = r() % 30 == 0 ? 0 : -1;
                try {
                    m.try_emplace(k, std::to_string(k));
                    s.try_emplace(k, std::to_string(k));
                } catch (const std::bad_alloc&) {}
                faults::left = -1;
                CHECK(m.contains(k) == s.contains(k));
            }
            same(m, s);
            faults::left = static_cast<int>(r() % 2);
            try {
                o = m;
                same(o, s);
            } catch (const std::bad_alloc&) { CHECK(o.empty()); }
            faults::left = -1;
            o = std::move(m); // Between allocators that differ.
            same(o, s);
        }
        CHECK(faults::live[0] == 0 && faults::live[1] == 0);
    }
    const std::vector<std::pair<int, std::string>> source = [] {
        std::vector<std::pair<int, std::string>> all;
        for (int i = 0; i < 2000; ++i) all.emplace_back(i, std::to_string(i));
        return all;
    }();
    for (int at = 0; at < 12; ++at) { // While a range is copied in.
        faults::left = at;
        try { map m(source.begin(), source.end(), faults::allocator<int>(0)); } catch (const std::bad_alloc&) {}
        faults::left = -1;
        CHECK(faults::live[0] == 0);
    }
}

struct brittle { // Fails while it is made or copied.
    static inline int left = -1;
    int v;
    brittle(int x) : v(x) { step(); }
    brittle(const brittle& o) : v(o.v) { step(); }
    brittle(brittle&& o) noexcept : v(o.v) {}
    static void step() { if (left >= 0 && left-- == 0) throw 1; }
    friend bool operator==(const brittle&, const brittle&) = default;
};
void throwing_values() {
    engine r(1);
    vibes::growmap<int, brittle> m;
    std::map<int, brittle> s;
    for (int i = 0; i < 20000; ++i) {
        const int k = static_cast<int>(r() % 6000);
        brittle::left = r() % 5 ? -1 : 0;
        bool made = true;
        try { m.try_emplace(k, i); } catch (int) { made = false; }
        brittle::left = -1;
        if (made) s.try_emplace(k, i);
        CHECK(m.size() == s.size());
    }
    same(m, s);
    for (int at = 0; at < 200; ++at) {
        brittle::left = at * 37;
        try { auto copy = m; same(copy, s); } catch (int) {}
        brittle::left = -1;
    }
}

void other_things() {
    vibes::growset<int> s{3, 1, 3};
    CHECK(s.size() == 2 && s == vibes::growset<int>({1, 3}) && s != vibes::growset<int>({1, 2}));
    vibes::growset<double> d{0.0, -0.0, std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::quiet_NaN()};
    CHECK(d.size() == 2 && d.contains(-0.0) && d.contains(std::numeric_limits<double>::quiet_NaN()));
    vibes::growmap<int, int> m;
    CHECK(m[5] == 0 && ++m[5] == 1 && m.size() == 1);
    bool thrown = false;
    try { m.at(6); } catch (const std::out_of_range&) { thrown = true; }
    CHECK(thrown);
    vibes::growmap<arc, int> arcs;
    arcs.try_emplace(arc(1, 2), 3);
    CHECK(arcs.find(arc(1, 2))->second == 3 && arcs.find(arc(2, 1)) == arcs.end() && (*arcs.begin()).first == arc(1, 2));
    // Numbering, with the size taken before the insertion.
    vibes::growmap<edge, int> number;
    for (int i = 0; i < 100000; ++i) CHECK(number.try_emplace(edge{i / 3, i / 3 + i % 3}, static_cast<int>(number.size())).first->second == i);
    // Keys in order after a large reserve(), up and down, and then others.
    for (const int sign : {1, -1}) {
        vibes::growset<long> x(300000);
        for (long i = 0; i < 300000; ++i) x.insert(sign * i);
        for (long i = 0; i < 300000; ++i) x.insert(i * 0x7654321 + 5);
        for (long i = 0; i < 300000; ++i) CHECK(x.contains(sign * i) && x.contains(i * 0x7654321 + 5));
    }
}

} // namespace

int main() {
    const auto below = [](std::uint64_t n) { return [n](engine& r) { return static_cast<int>(r() % n) - static_cast<int>(n / 2); }; };
    if (in_part(0)) {
        maps<int, int>(below(50000), 60000);
        maps<int, std::string>([](engine& r) { return static_cast<int>(r()); }, 30000);
        maps<short, int>([](engine& r) { return static_cast<short>(r()); }, 60000);
        maps<color, int>([](engine& r) { return static_cast<color>(r() % 3); }, 100);
        failures();
        throwing_values();
        other_things();
    }
    if (in_part(1)) {
        maps<long, int>([](engine& r) { return static_cast<long>(r() % 9000) * 4096; }, 60000);
        maps<double, int>([](engine& r) { return static_cast<double>(r() % 30000) / 7 - 1000; }, 60000);
        maps<int*, int>([](engine& r) { return reinterpret_cast<int*>(0x7f0000000000 + 48 * (r() % 30000)); }, 60000);
        maps<std::uint64_t, int>([](engine& r) { return r() % 30000 << 44; }, 60000); // Only the high bits differ.
    }
    if (in_part(2)) {
        maps<std::pair<int, int>, double>([](engine& r) { const int a = static_cast<int>(r() % 10000) - 5000; return std::pair(a, a + static_cast<int>(r() % 7) - 3); }, 60000);
        maps<edge, int>([](engine& r) { const int a = static_cast<int>(r() % 10000); return edge{a, a + static_cast<int>(r() % 7)}; }, 60000);
        maps<triangle, std::string>([](engine& r) { const int a = static_cast<int>(r() % 1000); return triangle{a, a + static_cast<int>(r() % 7), a + static_cast<int>(r() % 9)}; }, 60000);
        maps<std::array<float, 3>, int>([](engine& r) { return std::array{static_cast<float>(r() % 30), static_cast<float>(r() % 30), -static_cast<float>(r() % 30)}; }, 60000);
    }
    if (in_part(3)) {
        maps<std::array<double, 3>, int>([](engine& r) { return std::array{static_cast<double>(r() % 30), static_cast<double>(r() % 30), -static_cast<double>(r() % 30)}; }, 60000);
        maps<std::tuple<int, long, short>, int>([](engine& r) { return std::tuple(static_cast<int>(r() % 30), static_cast<long>(r() % 40), static_cast<short>(r() % 50)); }, 60000);
        // The key that looks like a free cell.
        maps<std::uint32_t, int>([](engine& r) { return r() % 3 ? static_cast<std::uint32_t>(r() % 9000) : 0x7d2e4961u; }, 60000);
        maps<std::uint64_t, std::string>([](engine& r) { return r() % 3 ? r() % 9000 : std::uint64_t{0x8f3c1a5b7d2e4961u}; }, 6000);
    }
    std::puts("ok");
}
