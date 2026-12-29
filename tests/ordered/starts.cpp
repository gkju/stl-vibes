// Strings that start alike, of which nodes leave the common start out, against std.
#include <vibes/map.hpp>
#include <vibes/set.hpp>

#include "keys.hpp"

#include <functional>
#include <iterator>
#include <map>
#include <random>
#include <set>
#include <string>
#include <string_view>

namespace {

struct source {
    std::mt19937_64 rng;
    int kind;

    unsigned below(unsigned n) { return static_cast<unsigned>(rng() % n); }
    std::string operator()() {
        std::string s;
        switch (kind) {
        case 0: // One long start.
            return "/usr/include/project/" + std::to_string(below(100000)) + ".hpp";
        case 1: { // Starts of many lengths, as in a tree of directories.
            static const char* const names[] = {"/", "/src/", "/src/common/", "/src/common/detail/", "/include/", "/tests/data/large/", "a", "/share"};
            for (int i = 0; i < 4; ++i) s += names[below(8)];
            return s + std::to_string(below(60));
        }
        case 2: // Nearly every length of start occurs.
            for (unsigned i = below(30); i > 0; --i) s.push_back(below(12) ? 'a' : 'b');
            return s;
        case 3: { // Zeros look like the end of a text in its code, and 255 has a sign.
            static constexpr std::string_view parts[] = {"alpha/", "alphabet/", "al", std::string_view("\0\0", 2), "\xff"};
            for (unsigned i = below(6); i > 0; --i) s += parts[below(5)];
            return s;
        }
        case 4: // Now and then a key that starts differently, before or after all others.
            if (below(400) == 0) return below(2) ? "" : "zzz" + std::to_string(below(9));
            return "https://www.example.com/a/long/common/start/" + std::to_string(below(30000));
        default:
            for (unsigned i = below(9); i > 0; --i) s.push_back(static_cast<char>('a' + below(26)));
            return s;
        }
    }
};

template<class S, class M>
void differential(std::uint64_t seed, int kind, std::size_t most, int steps) {
    constexpr bool multi = !requires(S& s, const std::string& k) { s.insert(k).second; };
    source key{std::mt19937_64(seed), kind};
    S s;
    M model;
    const auto same = [&](typename S::const_iterator it, typename M::const_iterator m) {
        CHECK((it == s.end()) == (m == model.end()));
        if (m != model.end()) CHECK(*it == *m);
    };
    const auto equal = [&](const S& x) { CHECK(x.size() == model.size() && std::equal(x.begin(), x.end(), model.begin())); };
    bool grow = true;
    for (int i = 0; i < steps; ++i) {
        if (model.size() > most) grow = false;
        if (model.empty()) grow = true;
        const std::string k = key();
        const unsigned op = key.below(100);
        if (op < (grow ? 55u : 15u)) {
            if constexpr (multi) same(s.insert(k), model.insert(k));
            else CHECK(s.insert(k).second == model.insert(k).second);
        } else if (op < 60 && !model.empty()) { // Remove a key near k.
            auto m = model.lower_bound(k);
            if (m == model.end()) --m;
            const std::string near = *m;
            if (op % 2) CHECK(s.erase(near) == model.erase(near));
            else same(s.erase(s.lower_bound(near)), model.erase(model.lower_bound(near)));
        } else if (op < 62) same(s.insert(s.lower_bound(k), k), model.insert(model.lower_bound(k), k));
        else if (op == 62 && !grow) {
            auto a = s.lower_bound(k), b = a;
            auto x = model.lower_bound(k), y = x;
            for (unsigned n = key.below(60); n > 0 && y != model.end(); --n) ++b, ++y;
            same(s.erase(a, b), model.erase(x, y));
        } else if (op == 63 && key.below(20) == 0) {
            S t(s);
            check_tree(t);
            equal(t);
            if (key.below(2)) s = std::move(t);
            else s.swap(t);
        } else if (op == 64 && key.below(50) == 0) {
            const S t(model.begin(), model.end());
            check_tree(t);
            s = t;
        } else {
            same(s.find(k), model.find(k));
            same(s.lower_bound(k), model.lower_bound(k));
            same(s.upper_bound(k), model.upper_bound(k));
            CHECK(s.contains(k) == model.contains(k) && s.count(k) == model.count(k));
            const auto [a, b] = s.equal_range(k);
            const auto [x, y] = model.equal_range(k);
            same(a, x);
            same(b, y);
        }
        if (model.size() < 60 || i % 16 == 0) check_tree(s);
        if (i % 512 == 0) {
            equal(s);
            for (const auto& x : model) CHECK(s.contains(x));
        }
    }
    check_tree(s);
    equal(s);
}

template<class C>
void runs(std::uint64_t seed, int kind) {
    using str = std::string;
    for (const std::size_t most : {6, 40, 120, 1500, 5000}) {
        const int steps = most < 200 ? 3000 : static_cast<int>(most) * 5;
        differential<vibes::set<str, C>, std::set<str, C>>(seed++, kind, most, steps);
        differential<vibes::multiset<str, C>, std::multiset<str, C>>(seed++, kind, most, steps / 2);
    }
}

// Values follow their keys when nodes leave out more or less.
void maps() {
    source key{std::mt19937_64(5), 4};
    vibes::map<std::string, int> m;
    std::map<std::string, int> model;
    for (int i = 0; i < 20000; ++i) {
        const std::string k = key();
        m[k] = model[k] = i;
        if (i % 3 == 0) {
            const std::string gone = key();
            CHECK(m.erase(gone) == model.erase(gone));
        }
    }
    check_tree(m);
    CHECK(std::equal(m.begin(), m.end(), model.begin(), model.end()));
}

} // namespace

int main() {
    if constexpr (in_part(0)) runs<std::less<std::string>>(1, 0), runs<std::less<std::string>>(11, 1), maps();
    if constexpr (in_part(1)) runs<std::less<>>(21, 2), runs<std::less<>>(31, 3);
    if constexpr (in_part(2)) runs<std::greater<std::string>>(41, 1), runs<std::greater<>>(51, 4);
    if constexpr (in_part(3)) runs<std::less<std::string>>(61, 4), runs<std::less<std::string>>(71, 5), runs<std::greater<>>(81, 3);
}
