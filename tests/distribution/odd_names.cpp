// Names and keys that are hard for tools/profile: one name with two types of key, names
// that differ only in signs, a member of a class, a container without a name, infinity,
// and large whole numbers that are close together.
// As in tuned.cpp, the program is recorded and then built with the choices.
#include <vibes/tuned.hpp>

#include <cmath>
#include <cstdio>
#include <limits>
#include <random>

namespace {
using times = vibes::tuned_set<"times", double>;
using walked = vibes::tuned_set<"walked", int>;
using large = vibes::tuned_set<"large", std::int64_t>;
std::uint64_t sum = 0;

struct library {
    struct shelf {
        vibes::tuned_set<"library::shelf::books_", int> books_;
    };
    shelf first;
};

template<class Set, class Make>
void fill(Set& s, Make make) {
    std::mt19937_64 rng(1);
    for (int i = 0; i < 100000; ++i) {
        const auto k = make(rng());
        if (s.size() < 30000) s.insert(k);
        sum += s.contains(make(rng()));
    }
}
} // namespace

int main() {
    vibes::tuned_set<"shared", int> a;
    vibes::tuned_set<"shared", std::int64_t> b;
    vibes::tuned_set<"a-b", std::uint32_t> c;
    vibes::tuned_set<"a+b", std::uint32_t> d;
    times t;
    walked w;
    large l;
    fill(a, [](std::uint64_t r) { return static_cast<int>(r >> 33); });
    fill(b, [](std::uint64_t r) { return static_cast<std::int64_t>(r % 100000); });
    const auto curve = [](std::uint64_t r) { return static_cast<std::uint32_t>(std::pow(static_cast<double>(r >> 40) / (1 << 24), 4) * 4e9); };
    fill(c, curve);
    fill(d, curve);
    t.insert(std::numeric_limits<double>::infinity());
    t.insert(-std::numeric_limits<double>::infinity());
    fill(t, [](std::uint64_t r) { return std::exp(static_cast<double>(r >> 40) / (1 << 22)) - 5; });
    fill(w, [](std::uint64_t r) { return static_cast<int>(r >> 33); });
    w.for_each([](int k) { sum = sum * 31 + static_cast<std::uint64_t>(k); });
    fill(l, [](std::uint64_t r) { return (std::int64_t{1} << 62) + static_cast<std::int64_t>(r % 20000000); });
    library lib;
    std::mt19937_64 rng(2);
    for (int i = 0; i < 20000; ++i) lib.first.books_.insert(static_cast<int>(rng() >> 33));
#ifdef VIBES_RECORD
    vibes::recorded<vibes::fastset<int>> unnamed; // Known by its file and line, so nothing can be chosen for it.
    for (int i = 0; i < 20000; ++i) unnamed.insert(static_cast<int>(rng() >> 33));
#endif
    std::printf("%llu\n", static_cast<unsigned long long>(sum));
}
