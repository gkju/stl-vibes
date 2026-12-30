// Calls of std::ranges algorithms. switch.py expects ours in every line with "ours", and
// only there. It also checks that ours does the work there and doesn't hand it to std.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <list>
#include <ranges>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ranges = std::ranges;

struct item { int key; long value; };
struct limits { static const int undefined = 3; static constexpr int defined = 3; };
struct __attribute__((packed)) header { char kind; int length; };

// The hot call of the linker mold: signed keys in unsigned numbers, through an alias.
template<class E>
struct section {
    std::vector<std::uint32_t> offsets{0, 4, 9, 30};
    long find(std::int64_t at) {
        return ranges::upper_bound(offsets, at) - 1 - offsets.begin(); // ours
    }
};

namespace by_directive {
using namespace std::ranges;
long threes(const std::vector<int>& v) { return count(v, 3); } // ours
}
namespace by_declaration {
using std::ranges::find;
long three(const std::vector<int>& v) { return find(v, 3) - v.begin(); } // ours
}

constexpr long constant() {
    std::array<int, 3> a{1, 2, 3};
    return ranges::find(a, 3) - a.begin(); // ours
}
static_assert(constant() == 2);

#define SORT(v) std::ranges::sort(v)

template<class R>
void show(const R& r) {
    for (const auto& x : r) std::printf("%g ", static_cast<double>(x));
    std::printf("\n");
}

// Ours for the numbers, and std's inside of ours for the rest.
template<class R>
void sort_any(R& r) { std::ranges::sort(r); } // ours, or std

void orders() {
    std::vector<int> v{3, 1, 3, 2, 8, 0, 5};
    ::std::ranges::sort(v, std::greater{}); // ours
    show(v);
    std :: ranges :: sort(v.begin(), v.end(), ranges::less{}); // ours
    show(v);
    ranges::stable_sort(v, ranges::greater()); // ours
    ranges::partial_sort(v, v.begin() + 3); // ours
    ranges::nth_element(v.begin(), v.begin() + 3, v.end(), std::greater<int>{}); // ours
    std::printf("%d\n", v[3]);
    int raw[] = {5, 4, 9};
    std::ranges::sort(raw, raw + 2); // ours
    show(raw);
    std::ranges::sort(raw); // ours
    show(raw);
    std::ranges::sort(std::span(raw, 2), std::greater{}); // ours
    show(raw);
    SORT(v);
    std::printf("%d\n", ranges::binary_search(v, 3L)); // ours
    std::printf("%d\n", ranges::equal_range(v, 3).size() == 2); // ours
    std::printf("%d\n", *ranges::lower_bound(v, 4)); // ours
    std::printf("%d\n", *ranges::min_element(v, std::greater{})); // ours
    std::printf("%d\n", *ranges::minmax_element(v).max); // ours
    std::printf("%d %d %d\n", ranges::max(v), ranges::min(v), ranges::minmax(v).max); // ours
    std::printf("%d %d\n", ranges::is_sorted(v), ranges::is_heap(v)); // ours
    std::printf("%d\n", *ranges::max_element(v, {}, [](int x) { return -x; }));
    ranges::sort(v, {}, [](int x) { return -x; });
    ranges::sort(v, std::greater{}, std::identity{});
    ranges::sort(v, [](int x, int y) { return x % 3 < y % 3; });
    show(v);
    ranges::sort(v, {});
    show(v);
    std::vector<item> items{{2, 1}, {1, 2}};
    ranges::sort(items, {}, &item::key);
    std::printf("%d\n", ranges::lower_bound(items, 2, {}, &item::key)->key);
    std::string text = "d,b,c";
    ranges::sort(text);
    std::printf("%s\n", text.c_str());
    std::vector<std::string> words{"b", "a"};
    ranges::sort(words);
    std::vector<double> d{2, 1};
    sort_any(words), sort_any(d);
    show(d);
    std::printf("%s\n", words[0].c_str());
    auto sorter = std::ranges::sort;
    sorter(v);
}

void searches() {
    std::vector<int> v{3, 1, 3, 3, 8, 8, 5};
    const std::vector<int> two{3, 8};
    const auto large = [](int x) { return x > 2; };
    std::printf("%d\n", static_cast<int>(ranges::count_if(std::span(v), large))); // ours
    std::printf("%d\n", static_cast<int>(ranges::count(std::string_view("a,b,c"), ','))); // ours
    std::printf("%d\n", static_cast<int>(ranges::adjacent_find(v) - v.begin())); // ours
    std::printf("%d\n", static_cast<int>(ranges::search(v, two).begin() - v.begin())); // ours
    std::printf("%d\n", static_cast<int>(ranges::find_end(v, two).begin() - v.begin())); // ours
    std::printf("%d\n", static_cast<int>(ranges::find_first_of(v, std::array{8, 5}) - v.begin())); // ours
    std::printf("%d\n", static_cast<int>(ranges::search_n(v, 2, 8).begin() - v.begin())); // ours
    std::printf("%d %d\n", ranges::equal(v, two), ranges::lexicographical_compare(two, v)); // ours
    std::printf("%d\n", static_cast<int>(ranges::mismatch(v, two).in1 - v.begin())); // ours
    std::printf("%d\n", ranges::binary_search(std::vector<int>{1, 2}, 2)); // ours
    std::printf("%d %d\n", ranges::any_of(v, large), static_cast<int>(ranges::find_if(v, large) - v.begin()));
    [[maybe_unused]] auto gone = ranges::find(std::vector<int>{1}, 1);
    std::printf("%d\n", static_cast<int>(ranges::count(v, 6, [](int x) { return 2 * x; })));
    std::printf("%d\n", *ranges::find(v | std::views::take(3), 1));
    std::printf("%d\n", static_cast<int>(ranges::count(std::vector<bool>(9), false)));
    std::list<int> l{2, 1};
    std::printf("%d\n", *ranges::max_element(l));
    std::printf("%d %d\n", ranges::max(1, 2), ranges::min({3, 1, 2}));
}

void changes() {
    std::vector<int> v{3, 1, 3, 3, 8, 8, 5};
    const std::vector<int> c{1, 2, 4}, b{2, 3};
    std::vector<int> out(9);
    std::vector<long> wide(9);
    const auto large = [](int x) { return x > 2; };
    const auto twice = [](int x) { return 2 * x; };
    std::printf("%d\n", static_cast<int>(ranges::copy_if(v, out.begin(), large).out - out.begin())); // ours
    std::printf("%d\n", static_cast<int>(ranges::remove_copy_if(v, out.begin(), large).out - out.begin())); // ours
    show(out);
    ranges::transform(v, out.begin(), twice); // ours
    ranges::transform(c, c, out.begin(), std::plus{}); // ours
    show(out);
    ranges::replace(v, 3, 4); // ours
    v.erase(ranges::unique(v).begin(), v.end()); // ours
    ranges::reverse(v); // ours
    show(v);
    ranges::rotate(v, v.begin() + 1); // ours
    v.erase(ranges::remove(v, 8).begin(), v.end()); // ours
    show(v);
    ranges::stable_partition(v, large); // ours
    show(v);
    ranges::merge(c, b, out.begin()); // ours
    show(out);
    ranges::set_union(c, b, out.begin()); // ours
    ranges::set_intersection(c, b, out.begin()); // ours
    ranges::set_difference(c, b, out.begin()); // ours
    show(out);
    ranges::fill(v, 7); // ours
    show(v);
    ranges::copy(c, out.begin());
    ranges::transform(v, wide.begin(), twice);
    ranges::copy_if(c, out.begin(), large, twice);
    ranges::remove_if(v, large, twice);
    ranges::sort(out, ranges::less{}, twice);
    show(out);
    show(wide);
}

// Never called, because even std needs the constant's address under sanitizers.
inline long undefined(const std::vector<int>& v) { return ranges::count(v, limits::undefined); }

// Ours would hand all of these to std, or not compile, unless marked.
void left_alone() {
    std::vector<int> v{3, 1, 3, 3, 8, 8, 5};
    std::vector<double> d{3, 4.5};
    std::vector<int> out(9);
    const auto large = [](int x) { return x > 2; };
    ranges::sort(v.begin(), v.cend());
    ranges::partial_sort(v.begin(), v.begin() + 2, v.cend());
    std::printf("%d\n", ranges::equal(v, std::span(v))); // ours
    std::printf("%d\n", ranges::equal(v.begin(), v.end(), v.cbegin(), v.cend())); // ours
    std::printf("%d\n", ranges::equal(v.begin(), v.end(), v.begin(), v.cend()));
    ranges::transform(v.begin(), v.end(), v.begin(), v.cend(), out.begin(), std::plus{});
    ranges::partition_copy(v, out.begin(), out.data() + 5, large); // ours
    ranges::copy_if(v.cbegin(), v.cend(), out.begin(), large); // ours
    std::printf("%d\n", ranges::binary_search(out.begin(), ranges::find(out, 0), 3)); // ours
    ranges::copy_if(std::vector<int>{1, 3}, out.begin(), large);
    ranges::minmax_element(std::vector<int>{1, 3});
    ranges::merge(v, std::vector<int>{1, 3}, out.begin());
    ranges::sort(v, std::greater<long>{});
    ranges::sort(v, std::less<int>{}); // ours
    std::printf("%d\n", static_cast<int>(ranges::lower_bound(v, 5, std::less<unsigned>{}) - v.begin()));
    std::printf("%d\n", static_cast<int>(ranges::lower_bound(v, 5u) - v.begin()));
    std::printf("%d\n", static_cast<int>(ranges::lower_bound(v, 4.5) - v.begin()));
    std::printf("%d\n", static_cast<int>(ranges::lower_bound(d, 4) - d.begin())); // ours
    std::printf("%d\n", static_cast<int>(ranges::count(v, 3.0)));
    std::printf("%d\n", static_cast<int>(ranges::count(v, 3u))); // ours
    std::printf("%d\n", static_cast<int>(ranges::count(d, 3))); // ours
    std::printf("%d\n", static_cast<int>(ranges::search_n(v, 2L, 3).begin() - v.begin())); // ours
    std::printf("%d\n", static_cast<int>(ranges::search_n(v, 2, 3L).begin() - v.begin()));
    ranges::replace(v, 3L, 4);
    ranges::replace(v, 4L, 3L); // ours
    ranges::fill(d, 0);
    ranges::fill(d, 0.0); // ours
    std::printf("%d\n", static_cast<int>(ranges::count(v, limits::defined))); // ours
    header h{'a', 3};
    std::printf("%d\n", static_cast<int>(ranges::count(v, h.length)));
    std::printf("%d\n", static_cast<int>(ranges::count(v, +h.length))); // ours
    show(v), show(d), show(out);
}

int main() {
    left_alone();
    section<int> s;
    section<char> t;
    std::printf("%ld %ld %ld\n", s.find(10), t.find(3), constant());
    const std::vector<int> v{1, 3, 3};
    std::printf("%ld %ld\n", by_directive::threes(v), by_declaration::three(v));
    orders();
    searches();
    changes();
}
