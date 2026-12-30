// Filters, partitions and counts under ordinary lambdas.
#include <vibes/algorithm.hpp>
#include "check.hpp"
#include "sizes.hpp"

#include <cmath>
#include <cstdint>
#include <iterator>
#include <limits>
#include <list>
#include <random>
#include <stdexcept>
#include <string>

template<class T, class P>
void filters(const std::vector<T>& input, P pred) {
    const auto n = input.size();
    const auto same = [](const std::vector<T>& a, const std::vector<T>& b) {
        return std::equal(a.begin(), a.end(), b.begin(), b.end(), [](T x, T y) { return x == y || (x != x && y != y); });
    };
    const auto a = input.begin(), b = input.end();
    const auto hits = std::count_if(a, b, pred);
    CHECK(vibes::count_if(a, b, pred) == hits);

    // Outputs have exactly the room the standard asks for.
    std::vector<T> got(hits), want(hits);
    CHECK(vibes::copy_if(a, b, got.begin(), pred) == got.end());
    std::copy_if(a, b, want.begin(), pred);
    CHECK(same(got, want));
    std::vector<T> got_rest(n - hits), want_rest(n - hits);
    CHECK(vibes::remove_copy_if(a, b, got_rest.begin(), pred) == got_rest.end());
    std::remove_copy_if(a, b, want_rest.begin(), pred);
    CHECK(same(got_rest, want_rest));

    // The ranges forms, with their own result types.
    namespace r = vibes::ranges;
    CHECK(r::count_if(input, pred) == hits);
    std::fill(got.begin(), got.end(), T{});
    const auto copied = r::copy_if(input, got.begin(), pred);
    CHECK(copied.in == b && copied.out == got.end() && same(got, want));
    CHECK(r::remove_copy_if(a, b, got_rest.begin(), pred).out == got_rest.end() && same(got_rest, want_rest));
    auto kept = input;
    const auto gone = r::remove_if(kept, pred);
    CHECK(gone.end() == kept.end() && gone.begin() == kept.begin() + (n - hits));
    kept.erase(gone.begin(), gone.end());
    CHECK(same(kept, want_rest));
    kept = input;
    CHECK(r::stable_partition(kept, pred).begin() == kept.begin() + hits);
    CHECK(std::equal(kept.begin(), kept.begin() + hits, want.begin(), [](T x, T y) { return x == y || x != x; }));
    kept = input;
    CHECK(r::partition(kept, pred).begin() == kept.begin() + hits && r::is_partitioned(kept, pred));

    std::vector<T> yes(hits), no(n - hits);
    const auto ends = vibes::partition_copy(a, b, yes.begin(), no.begin(), pred);
    CHECK(ends.first == yes.end() && ends.second == no.end());
    CHECK(same(yes, want) && same(no, want_rest));

    auto v = input;
    v.erase(vibes::remove_if(v.begin(), v.end(), pred), v.end());
    CHECK(same(v, want_rest));

    v = input;
    CHECK(vibes::stable_partition(v.begin(), v.end(), pred) == v.begin() + hits);
    auto w = want;
    w.insert(w.end(), want_rest.begin(), want_rest.end());
    CHECK(same(v, w));

    v = input;
    CHECK(vibes::partition(v.begin(), v.end(), pred) == v.begin() + hits);
    CHECK(std::all_of(v.begin(), v.begin() + hits, pred) && std::none_of(v.begin() + hits, v.end(), pred));
    // Same elements, compared as bytes so that NaN and signed zeros count too.
    const auto bytes = [](const std::vector<T>& x) {
        std::vector<std::string> s;
        for (const T& e : x) s.emplace_back(reinterpret_cast<const char*>(&e), sizeof e);
        std::sort(s.begin(), s.end());
        return s;
    };
    CHECK(bytes(v) == bytes(input));
}

template<class T>
void types() {
    std::mt19937 rng(5);
    for (int n : test_sizes<T>()) {
        for (int range : {2, 100}) {
            std::vector<T> input(n);
            for (auto& x : input) x = static_cast<T>(rng() % range);
            if constexpr (std::floating_point<T>)
                for (auto& x : input)
                    if (rng() % 8 == 0) x = std::array{std::numeric_limits<T>::quiet_NaN(), -T{0},
                                                       std::numeric_limits<T>::infinity()}[rng() % 3];
            const T low = 10, high = 60;
            filters(input, [](T x) { return x > 0; });
            filters(input, [&](T x) { return x >= low && x < high; });
            filters(input, [=](const T& x) { return x < low || x == high; });
            filters(input, [](T) { return true; });
            filters(input, [](T) { return false; });
            filters(input, [](T x) { return x != x; });
            filters(input, [](T x) { return static_cast<int>(x == x && x < 50 ? x : 0) % 3; }); // not a bool
        }
    }
}

// Each element is tested exactly once, in order, whatever the predicate remembers.
void calls() {
    std::vector<int> input(333);
    for (int i = 0; i < 333; ++i) input[i] = i;
    std::vector<int> seen, out(333), other(333);
    auto every_third = [&seen](const int& x) { seen.push_back(x); return seen.size() % 3 == 0; };
    const auto check = [&](auto run) {
        seen.clear();
        run();
        CHECK(seen == input);
    };
    check([&] { CHECK(vibes::copy_if(input.begin(), input.end(), out.begin(), every_third) == out.begin() + 111); });
    CHECK(out[0] == 2 && out[110] == 332);
    check([&] { vibes::remove_copy_if(input.begin(), input.end(), out.begin(), every_third); });
    check([&] { vibes::partition_copy(input.begin(), input.end(), out.begin(), other.begin(), every_third); });
    check([&] { auto v = input; vibes::remove_if(v.begin(), v.end(), every_third); });
#if (defined(_MSC_VER) && !defined(__clang__)) || defined(_LIBCPP_VERSION)
    { // Without vectors this is std's, and those of MSVC and libc++ work from both ends.
        seen.clear();
        auto v = input;
        vibes::stable_partition(v.begin(), v.end(), every_third);
        std::sort(seen.begin(), seen.end());
        CHECK(seen == input);
    }
#else
    check([&] { auto v = input; vibes::stable_partition(v.begin(), v.end(), every_third); });
#endif
    std::size_t tested = 0;
    auto v = input;
    vibes::partition(v.begin(), v.end(), [&](int x) { ++tested; return x % 2 == 0; });
    CHECK(tested == input.size());

    // An exception passes through and leaves the elements usable.
    v = input;
    bool caught = false;
    try {
        vibes::remove_if(v.begin(), v.end(), [](int x) { if (x == 200) throw std::runtime_error("stop"); return x % 2; });
    } catch (const std::runtime_error&) { caught = true; }
    CHECK(caught && v.size() == input.size());

    // Null outputs are fine if nothing goes there.
    int* none = nullptr;
    CHECK(vibes::copy_if(input.begin(), input.end(), none, [](int x) { return x < 0; }) == none);
    CHECK(vibes::partition_copy(input.data(), input.data() + 333, out.data(), none, [](int x) { return x >= 0; }).second == none);
}

int main() {
    types<std::uint8_t>();
    types<std::int8_t>();
    types<std::int16_t>();
    types<int>();
    types<std::uint64_t>();
    types<float>();
    types<double>();
    calls();
    // Other iterators, element types and constant evaluation keep to std.
    std::list<int> list{1, 2, 3, 4};
    CHECK(vibes::count_if(list.begin(), list.end(), [](int x) { return x > 2; }) == 2);
    std::vector<std::string> words(100, "a"), copied;
    vibes::copy_if(words.begin(), words.end(), std::back_inserter(copied), [](const std::string& s) { return s == "a"; });
    CHECK(copied == words);
    static_assert([] {
        int a[40] = {}, b[40] = {};
        a[7] = 3;
        return vibes::copy_if(a, a + 40, b, [](int x) { return x > 0; }) == b + 1 && b[0] == 3;
    }());
}
