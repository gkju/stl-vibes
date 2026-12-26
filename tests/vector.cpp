#include <vibes/vector.hpp>

#include "check.hpp"

#include <cstdint>
#include <random>
#include <ranges>
#include <sstream>
#include <string>
#include <vector>

using vibes::vector;
static_assert(std::ranges::contiguous_range<vector<int>>);
static_assert(std::ranges::contiguous_range<const vector<int>>);
static_assert(std::is_nothrow_move_constructible_v<vector<int>>);
static_assert(std::same_as<decltype(std::declval<const vector<int>&>()[0]), const int&>);

namespace {

void trace() {
    std::mt19937 rng(173);
    vector<int> v;
    std::vector<int> ref;
    for (int step = 0; step < 10000; ++step) {
        const auto i = rng() % (ref.size() + 1);
        const int x = static_cast<int>(rng() % 100);
        switch (rng() % 12) {
        case 0:
            v.push_back(x);
            ref.push_back(x);
            break;
        case 1:
            if (!ref.empty()) {
                v.pop_back();
                ref.pop_back();
            }
            break;
        case 2:
            v.resize(x);
            ref.resize(x);
            break;
        case 3:
            v.resize(x, x);
            ref.resize(x, x);
            break;
        case 4:
            v.reserve(x);
            ref.reserve(x);
            break;
        case 5:
            v.shrink_to_fit();
            ref.shrink_to_fit();
            break;
        case 6: {
            auto pos = v.insert(v.begin() + i, x);
            ref.insert(ref.begin() + i, x);
            CHECK(pos == v.begin() + i);
            break;
        }
        case 7:
            v.insert(v.begin() + i, x % 8, x);
            ref.insert(ref.begin() + i, x % 8, x);
            break;
        case 8:
            v.insert(v.begin() + i, {x, x + 1, x + 2});
            ref.insert(ref.begin() + i, {x, x + 1, x + 2});
            break;
        case 9: {
            const auto j = i + rng() % (ref.size() - i + 1);
            auto pos = v.erase(v.begin() + i, v.begin() + j);
            ref.erase(ref.begin() + i, ref.begin() + j);
            CHECK(pos == v.begin() + i);
            break;
        }
        case 10:
            if (!ref.empty()) {
                v.push_back(v.back());
                ref.push_back(ref.back());
            }
            break;
        case 11:
            v.assign(x % 20, x);
            ref.assign(x % 20, x);
            break;
        }
        CHECK(v.size() <= v.capacity());
        CHECK(std::ranges::equal(v, ref));
        CHECK(v.end() - v.begin() == static_cast<std::ptrdiff_t>(v.size()));
    }
}

struct tracked {
    static inline int live = 0, budget = -1;
    int x;
    explicit tracked(int value) : x(value) {
        if (budget == 0) throw std::runtime_error("construction");
        if (budget > 0) --budget;
        ++live;
    }
    tracked(const tracked& other) : tracked(other.x) {}
    tracked(tracked&& other) noexcept(false) : tracked(other.x) { other.x = -1; }
    tracked& operator=(const tracked&) = default;
    ~tracked() { --live; }
};

void exceptions() {
    vector<tracked> v;
    for (int i = 0; i < 4; ++i) v.emplace_back(i);
    v.shrink_to_fit();
    const auto old = v.data();
    // Fail construction of the new element, the prefix, then the suffix.
    for (int budget = 0; budget < 5; ++budget) {
        tracked::budget = budget;
        try {
            v.emplace(v.begin() + 2, v[3]);
            CHECK(false);
        } catch (const std::runtime_error&) {}
        CHECK(tracked::live == 4 && v.data() == old && v.size() == 4);
        for (int i = 0; i < 4; ++i) CHECK(v[i].x == i);
    }
    tracked::budget = 2;
    try {
        vector<tracked> copy(v);
        CHECK(false);
    } catch (const std::runtime_error&) {}
    CHECK(tracked::live == 4);
    tracked::budget = -1;
    v.reserve(12);
    v.resize(7, v.front());
    CHECK(tracked::live == 7);
    v.erase(v.begin() + 2);
    CHECK(tracked::live == 6);
    v.clear();
    CHECK(tracked::live == 0 && v.capacity() == 12);
    try {
        v.reserve(v.max_size() + 1);
        CHECK(false);
    } catch (const std::length_error&) {}
    try {
        v.at(0);
        CHECK(false);
    } catch (const std::out_of_range&) {}
}

void storage() {
    vector<std::string> a{"alpha", "beta"};
    a.push_back(a.front());
    CHECK(a.back() == "alpha");
    a.reserve(8);
    auto saved = &a.front();
    auto pos = a.emplace(a.begin() + 1, a[2]);
    CHECK(*pos == "alpha" && saved == a.data() && a[2] == "beta");
    a.insert(a.begin() + 1, 2, a[2]);
    CHECK(a[1] == "beta" && a[2] == "beta" && a.data() == saved);
    a.resize(16, a[1]);
    CHECK(a.back() == "beta" && a.front() == "alpha");
    auto b = a;
    CHECK(b == a && b.data() != a.data());
    saved = b.data();
    vector<std::string> c(std::move(b));
    CHECK(b.empty() && c.data() == saved);
    b = c;
    a = std::move(c);
    CHECK(a.data() == saved && b == a);
    swap(a, b);
    CHECK(saved == b.data() && *b.rbegin() == "beta");
    b = {"test"};
    CHECK(b.size() == 1 && b.at(0) == "test");

    vector<std::unique_ptr<int>> owned;
    owned.emplace_back(std::make_unique<int>(3));
    owned.insert(owned.begin(), std::make_unique<int>(2));
    owned.reserve(8);
    owned.emplace(owned.begin() + 1, std::make_unique<int>(4));
    owned.erase(owned.begin());
    CHECK(*owned.front() == 4 && *owned.back() == 3);

    std::istringstream input("1 2 3 4 5");
    using stream = std::istream_iterator<int>;
    vector<int> values(stream{input}, stream{});
    std::istringstream insert("6 7 8");
    values.insert(values.begin() + 1, stream{insert}, stream{});
    CHECK(values == vector{1, 6, 7, 8, 2, 3, 4, 5});
    CHECK(vector<int>(5) == vector{0, 0, 0, 0, 0});
    vector<int> compacted(256, 3);
    compacted[0] = 4;
    compacted[125] = 7;
    CHECK(vibes::erase_if(compacted, vibes::less_than{4}) == 254);
    CHECK(compacted == vector{4, 7});
    CHECK(vibes::erase(compacted, 7) == 1 && compacted == vector{4});
    CHECK(vibes::erase(compacted, 9) == 0);
    struct alignas(128) aligned { int x; };
    vector<aligned> blocks(3);
    CHECK(reinterpret_cast<std::uintptr_t>(blocks.data()) % alignof(aligned) == 0);
}

} // namespace

int main() {
    trace();
    exceptions();
    storage();
}
