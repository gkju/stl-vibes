// smallmap against std::map, around the size at which it gets a table.
#include <vibes/small.hpp>

#include "../faults.hpp"
#include "check.hpp"

#include <map>
#include <memory>
#include <random>
#include <string>
#include <unordered_map>

namespace {

template<class M, class S>
void same(const M& m, const S& s) {
    CHECK(m.size() == s.size() && m.empty() == s.empty());
    std::size_t n = 0;
    for (auto&& [k, v] : m) {
        ++n;
        CHECK(s.at(k) == v);
    }
    CHECK(n == s.size());
}

template<class K, class V, std::size_t N, class MakeKey, class MakeValue>
void maps(MakeKey key, MakeValue value) {
    std::mt19937_64 r(N);
    using map = vibes::smallmap<K, V, N>;
    map m, other;
    std::map<K, V> s, t;
    for (int i = 0; i < 200000; ++i) {
        const K k = key(r() % (r() % 50 ? N + 2 : 40));
        switch (r() % 12) {
        case 0: case 1: {
            const V v = value(r());
            const auto a = m.try_emplace(k, v);
            const auto b = s.try_emplace(k, v);
            CHECK(a.second == b.second && a.first->first == k && a.first->second == b.first->second);
            break;
        }
        case 2: {
            const V v = value(r());
            CHECK(m.insert_or_assign(k, v).second == s.insert_or_assign(k, v).second);
            break;
        }
        case 3: if (!s.empty()) { // From the map itself, which may move everything for it.
            const auto& [from, v] = *s.begin();
            CHECK(m.emplace(k, m.at(from)).second == s.emplace(k, V(v)).second);
            break;
        }
        [[fallthrough]];
        case 4: case 5: CHECK(m.erase(k) == s.erase(k)); break;
        case 6: {
            const auto it = m.find(k);
            const auto j = s.find(k);
            CHECK((it == m.end()) == (j == s.end()) && m.contains(k) == s.contains(k));
            if (j != s.end()) {
                CHECK(it->second == j->second);
                m.erase(it);
                s.erase(j);
            }
            break;
        }
        case 7: if (r() % 8 == 0) {
            m.clear();
            s.clear();
        }
        break;
        case 8: {
            map copy = m;
            CHECK(copy == m);
            same(copy, s);
            m = std::move(copy);
            CHECK(copy.empty());
            break;
        }
        case 9:
            swap(m, other);
            swap(s, t);
            break;
        case 10: {
            const auto odd = [](const auto& e) { return e.second == V() || e.first < K(); };
            CHECK(erase_if(m, odd) == erase_if(s, odd));
            break;
        }
        case 11: { // Every element once, although some go on the way.
            std::size_t seen = 0;
            const std::size_t before = s.size();
            for (auto it = m.begin(); it != m.end(); ++seen) {
                CHECK(s.contains(it->first));
                if (r() % 3 == 0) {
                    s.erase(it->first);
                    it = m.erase(it);
                } else ++it;
            }
            CHECK(seen == before);
            break;
        }
        }
        same(m, s);
    }
}

struct brittle {
    static inline int left = -1, alive = 0;
    int v;
    brittle(int x = 0) : v(x) { step(); }
    brittle(const brittle& o) : v(o.v) { step(); }
    brittle(brittle&& o) noexcept : v(o.v) { ++alive; }
    brittle& operator=(const brittle&) = default;
    ~brittle() { --alive; }
    static void step() {
        if (left >= 0 && left-- == 0) throw 1;
        ++alive;
    }
};

void throwing_values() {
    std::mt19937_64 r(2);
    for (int round = 0; round < 2000; ++round) {
        vibes::smallmap<int, brittle> m;
        std::map<int, int> s;
        for (int i = 0; i < 20; ++i) {
            const int k = static_cast<int>(r() % 5);
            brittle::left = r() % 3 ? -1 : static_cast<int>(r() % 3);
            try {
                if (r() % 4) {
                    m.try_emplace(k, i);
                    s.try_emplace(k, i);
                } else {
                    auto copy = m;
                    m = copy;
                }
            } catch (int) {}
            brittle::left = -1;
            CHECK(m.size() == s.size());
            for (const auto& [a, b] : s) CHECK(m.at(a).v == b);
        }
    }
    CHECK(brittle::alive == 0);
}

// Memory runs out at each step of the way to a table that allocates every element.
void no_memory() {
    const auto text = [](int i) { return "a text that is too long for the small form " + std::to_string(i); };
    using rest = std::unordered_map<std::string, std::string, std::hash<std::string>, std::equal_to<std::string>, faults::allocator<std::pair<const std::string, std::string>>>;
    for (int at = 0; at < 8; ++at) {
        {
            vibes::smallmap<std::string, std::string, 3, rest> m;
            for (int i = 0; i < 3; ++i) m.try_emplace(text(i), text(-i));
            faults::left = at;
            bool made = true;
            try { m.try_emplace(text(3), text(-3)); } catch (const std::bad_alloc&) { made = false; }
            faults::left = -1;
            CHECK(m.size() == (made ? 4u : 3u) && m.contains(text(3)) == made);
            for (int i = 0; i < 3; ++i) CHECK(m.at(text(i)) == text(-i));
            m.try_emplace(text(3), text(-3));
            CHECK(m.size() == 4);
        }
        CHECK(faults::live[0] == 0);
    }
}

} // namespace

int main() {
    no_memory();
    const auto number = [](std::uint64_t i) { return static_cast<int>(i); };
    const auto text = [](std::uint64_t i) { return "a text that is too long for the small form " + std::to_string(i % 100); };
    maps<int, int, 1>(number, number);
    maps<int, std::string, 2>(number, text);
    maps<std::string, std::string, 2>(text, text);
    maps<std::string, int, 4>(text, number);
    throwing_values();
    vibes::smallmap<int, std::unique_ptr<int>> only_moves;
    for (int i = 0; i < 9; ++i) only_moves.try_emplace(i, std::make_unique<int>(i));
    auto to = std::move(only_moves);
    for (int i = 0; i < 9; ++i) CHECK(*to.at(i) == i);
    std::puts("ok");
}
