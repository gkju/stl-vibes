// lazyset and lazymap against std::set and std::map. Their leaves are sorted by whatever walks them first, so
// iterators from before that have to find their elements again.
#include <vibes/fastmap.hpp>
#include <vibes/fastset.hpp>

#include "check.hpp"

#include <map>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>
#ifdef __linux__
#include <sys/mman.h>
#endif

namespace {

using engine = std::mt19937;

template<class K, class V, class C = std::less<K>>
void maps(int range, int steps, int rounds = 20) {
    for (int round = 0; round < rounds; ++round) {
        engine r(static_cast<unsigned>(round));
        using map = vibes::lazymap<K, V, C>;
        using model = std::map<K, V, C>;
        map m;
        vibes::lazyset<K, C> set;
        model s;
        auto kept = m.end();
        K kept_key{};
        bool have = false;
        const auto same = [&](const auto& it, const auto& j) {
            CHECK((it == m.end()) == (j == s.end()));
            if (j != s.end()) CHECK(it->first == j->first && it->second == j->second);
        };
        for (int i = 0; i < steps; ++i) {
            K k = static_cast<K>(static_cast<int>(r() % static_cast<unsigned>(range)) - range / 2);
            switch (r() % 14) {
            case 0: case 1: case 2: case 3: case 4: {
                const V v = [&] { if constexpr (std::is_same_v<V, std::string>) return std::to_string(r() * 1'000'000'000L); else return static_cast<V>(r() % 100); }();
                const auto a = m.try_emplace(k, v);
                const auto b = s.try_emplace(k, v);
                CHECK(a.second == b.second && set.insert(k).second == b.second);
                same(a.first, b.first);
                break;
            }
            case 5:
                CHECK(m.erase(k) == s.erase(k));
                set.erase(k);
                break;
            case 6: { // What comes after an erased element is only looked for when it is asked for.
                const auto it = m.find(k);
                const auto j = s.find(k);
                same(it, j);
                if (j == s.end()) break;
                auto a = m.erase(it);
                auto b = s.erase(j);
                const auto c = set.erase(set.find(k));
                if (r() % 2) break;
                same(a, b);
                CHECK((c == set.end()) == (b == s.end()));
                if (b == s.end()) break;
                CHECK(*c == b->first);
                if (r() % 2) same(++a, ++b);
                break;
            }
            case 7: {
                auto it = m.lower_bound(k);
                auto j = s.lower_bound(k);
                for (int n = static_cast<int>(r() % 100); n > 0 && j != s.end(); --n) same(it++, j++);
                same(it, j);
                break;
            }
            case 8: {
                auto it = m.upper_bound(k);
                auto j = s.upper_bound(k);
                for (int n = static_cast<int>(r() % 100); n > 0 && j != s.begin(); --n) same(--it, --j);
                break;
            }
            case 9:
                if (const auto it = m.find(k); it != m.end()) {
                    kept = it;
                    kept_key = k;
                    have = true;
                }
                break;
            case 10: if (have) { // From before any number of changes.
                const auto j = s.lower_bound(kept_key);
                same(kept, j);
                if (j != s.end() && j->first == kept_key) same(std::next(kept), std::next(j));
                break;
            }
            break;
            case 11: if (r() % 50 == 0) {
                auto it = m.begin();
                auto j = s.begin();
                while (j != s.end()) {
                    same(it, j);
                    if (r() % 3 == 0) {
                        set.erase(j->first);
                        it = m.erase(it);
                        j = s.erase(j);
                    } else {
                        ++it;
                        ++j;
                    }
                }
                CHECK(it == m.end());
            }
            break;
            case 12: if (r() % 50 == 0) {
                K to = static_cast<K>(k + static_cast<K>(range / 50));
                if (C()(to, k)) std::swap(k, to);
                same(m.erase(m.lower_bound(k), m.lower_bound(to)), s.erase(s.lower_bound(k), s.lower_bound(to)));
                set.erase(set.lower_bound(k), set.lower_bound(to));
            }
            break;
            case 13:
                if (r() % 400 == 0) {
                    m.clear();
                    set.clear();
                    s.clear();
                    have = false;
                } else if (r() % 20 == 0) {
                    auto copy = m;
                    CHECK(copy == m);
                }
                break;
            }
            CHECK(m.size() == s.size() && set.size() == s.size());
        }
        auto j = s.begin();
        for (auto&& [k, v] : m) {
            CHECK(k == j->first && v == j->second);
            ++j;
        }
        CHECK(j == s.end());
        auto back = s.rbegin();
        for (auto it = m.rbegin(); it != m.rend(); ++it, ++back) CHECK((*it).first == back->first);
        j = s.begin();
        for (const K k : set) CHECK(k == (j++)->first);
    }
}

// A range between iterators from find(), in leaves that nothing has sorted yet. Looking up one end sorts its leaf.
void ranges() {
    for (unsigned round = 0; round < 3000; ++round) {
        engine r(round);
        vibes::lazymap<int, int> m;
        std::map<int, int> s;
        for (int i = static_cast<int>(r() % 400) + 2; i > 0; --i) {
            const int k = static_cast<int>(r() % 1000);
            m.try_emplace(k, i);
            s.try_emplace(k, i);
        }
        int a = std::next(s.begin(), static_cast<long>(r() % s.size()))->first, b = std::next(s.begin(), static_cast<long>(r() % s.size()))->first;
        if (a > b) std::swap(a, b);
        const auto from = m.find(a), to = m.find(b);
        const auto next = m.erase(from, to);
        s.erase(s.find(a), s.find(b));
        CHECK(next->first == b && m.size() == s.size());
        auto j = s.begin();
        for (auto&& [k, v] : m) {
            CHECK(k == j->first && v == j->second);
            ++j;
        }
    }
}

// These iterators keep the object and the key. After a swap or a move the
// answer comes from the current contents of that object.
void old_iterators() {
    using set = vibes::lazyset<int>;
    set sets[2];
    std::set<int> model[2];
    std::vector<std::pair<set::iterator, int>> old[2];
    engine r(53);
    for (int round = 0; round < 80; ++round) {
        const unsigned a = r() % 2, b = 1 - a;
        for (int j = 0; j < 200; ++j) {
            const int key = static_cast<int>(r() % 2000);
            if (r() % 3) {
                auto it = sets[a].insert(key).first;
                model[a].insert(key);
                if (r() % 5 == 0) old[a].emplace_back(it, key);
            } else CHECK(sets[a].erase(key) == model[a].erase(key));
        }
        switch (r() % 6) {
        case 0:
            sets[a].swap(sets[b]);
            model[a].swap(model[b]);
            break;
        case 1:
            sets[a] = std::move(sets[b]);
            model[a] = std::move(model[b]);
            model[b].clear();
            break;
        case 2:
            sets[a].clear();
            model[a].clear();
            break;
        }
        for (int i = 0; i < 2; ++i) {
            for (const auto& [it, key] : old[i]) {
                const auto p = model[i].lower_bound(key);
                CHECK((it == sets[i].end()) == (p == model[i].end()));
                if (p != model[i].end()) CHECK(*it == *p && it == sets[i].find(*p));
            }
        }
    }
}

// The result of erase() only looks for the next element when it is used.
void put_back() {
    vibes::lazyset<int> s;
    for (int i = 0; i < 1000; ++i) s.insert(i);
    int steps = 0;
    for (auto it = s.begin(); it != s.end(); ++steps) {
        const int k = *it;
        it = s.erase(it);
        s.insert(k);
        CHECK(steps < 1000);
    }
    CHECK(steps == 1000 && s.size() == 1000);
    auto it = s.erase(s.find(500));
    s.insert(500);
    CHECK(*it == 501 && *--it == 500);
}

#ifdef __linux__
// Iterators from before a change find their elements in memory that can't be written, so reading never sorts.
alignas(4096) char room[1 << 20];
std::size_t taken = 0;
template<class T>
struct in_room {
    using value_type = T;
    in_room() = default;
    template<class U> in_room(const in_room<U>&) {}
    T* allocate(std::size_t n) {
        taken = (taken + alignof(T) - 1) / alignof(T) * alignof(T);
        T* p = reinterpret_cast<T*>(room + taken);
        taken += n * sizeof(T);
        CHECK(taken <= sizeof room);
        return p;
    }
    void deallocate(T*, std::size_t) {}
    friend bool operator==(in_room, in_room) { return true; }
};
void only_read() {
    vibes::lazymap<int, int, std::less<int>, in_room<std::pair<const int, int>>> m;
    std::map<int, int> s;
    engine r(1);
    const auto fill = [&](int n) {
        while (n-- > 0) {
            const int k = static_cast<int>(r() % 100000);
            m.try_emplace(k, n);
            s.try_emplace(k, n);
        }
    };
    fill(1000);
    std::vector<std::pair<decltype(m.find(0)), int>> kept;
    for (const auto& [k, v] : s) if (kept.size() % 3 || r() % 2) kept.emplace_back(m.find(k), k);
    fill(300);
    for (std::size_t i = 0; i < kept.size(); i += 2) { // The result means the next element.
        kept[i].first = m.erase(m.find(kept[i].second));
        s.erase(kept[i].second);
    }
    CHECK(mprotect(room, sizeof room, PROT_READ) == 0);
    for (std::size_t i = 0; i < kept.size(); ++i) {
        const auto& [it, k] = kept[i];
        const auto j = i % 2 ? s.lower_bound(k) : s.upper_bound(k);
        CHECK((it == m.end()) == (j == s.end()));
        if (j != s.end()) CHECK(it->first == j->first && it->second == j->second && it == m.find(j->first));
    }
    CHECK(mprotect(room, sizeof room, PROT_READ | PROT_WRITE) == 0);
}
#endif

} // namespace

int main() {
    if (in_part(0)) {
        ranges();
        put_back();
        old_iterators();
#ifdef __linux__
        only_read();
#endif
        maps<int, int>(5000, 20000);
        maps<int, int>(60, 5000); // Without a tree at times.
        maps<long, std::string, std::greater<long>>(3000, 15000);
        maps<int, int>(100000, 60000, 6);
    }
    if (in_part(1)) {
        maps<double, int>(5000, 20000);
        maps<float, char, std::greater<float>>(500, 20000);
        maps<unsigned, long>(5000, 20000);
        maps<short, int>(5000, 20000); // Too narrow for lazy leaves.
    }
    std::puts("ok");
}
