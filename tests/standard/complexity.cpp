// How often our algorithms and containers may call the caller's functions. The standard sets these
// limits, and the tests of libstdc++ and libc++ check few of them. "About" is where the standard
// says O(...). The factor we allow is then in the line.
#include <vibes/algorithm.hpp>
#include <vibes/map.hpp>
#include <vibes/numeric.hpp>
#include <vibes/set.hpp>
#include <vibes/unordered.hpp>

#include <cmath>
#include <cstdio>
#include <exception>
#include <functional>
#include <iterator>
#include <numeric>
#include <random>
#include <vector>

namespace {

long calls = 0, errors = 0;

void report(int line, const char* what, long most, bool exactly) {
    if (exactly ? calls != most : calls > most) {
        std::printf("line %d: %s made %ld calls, not %s%ld\n", line, what, calls, exactly ? "" : "at most ", most);
        ++errors;
    }
}
#define AT_MOST(limit, ...) do { calls = 0; __VA_ARGS__; report(__LINE__, #__VA_ARGS__, static_cast<long>(limit), false); } while (false)
#define EXACTLY(limit, ...) do { calls = 0; __VA_ARGS__; report(__LINE__, #__VA_ARGS__, static_cast<long>(limit), true); } while (false)

// The same for the call in vibes::ranges.
#define BOTH_AT_MOST(limit, name, ...) AT_MOST(limit, (void)vibes::name(__VA_ARGS__)); AT_MOST(limit, (void)vibes::ranges::name(__VA_ARGS__))
#define BOTH_EXACTLY(limit, name, ...) EXACTLY(limit, (void)vibes::name(__VA_ARGS__)); EXACTLY(limit, (void)vibes::ranges::name(__VA_ARGS__))

// Both on a fresh copy of the numbers.
#define MIXED_AT_MOST(limit, name, ...) AT_MOST(limit, fresh(); (void)vibes::name(__VA_ARGS__)); AT_MOST(limit, fresh(); (void)vibes::ranges::name(__VA_ARGS__))
#define MIXED_EXACTLY(limit, name, ...) EXACTLY(limit, fresh(); (void)vibes::name(__VA_ARGS__)); EXACTLY(limit, fresh(); (void)vibes::ranges::name(__VA_ARGS__))

const auto less = [](const auto& a, const auto& b) { ++calls; return a < b; };
const auto same = [](const auto& a, const auto& b) { ++calls; return a == b; };
const auto odd = [](int a) { ++calls; return a % 2 != 0; };
const auto never = [](int) { ++calls; return false; };
const auto plus = [](auto a, auto b) { ++calls; return a + b; };
const auto twice = [](int a) { ++calls; return a * 2; };
double log(double n) { return std::log2(n); }

// The merge sort of Microsoft's library first sorts 32 elements at a time by insertion, which takes up to
// 15.5 comparisons per element, so it goes past the standard's limit. Its minmax_element makes one too many.
// libc++ sorts up to 128 numbers by insertion, with up to 63.5 per element. All get their calls from us unchanged.
#if defined(_MSVC_STL_VERSION)
constexpr int sort_more = 16, minmax_more = 1;
#elif defined(_LIBCPP_VERSION)
constexpr int sort_more = 64, minmax_more = 0;
#else
constexpr int sort_more = 0, minmax_more = 0;
#endif

void algorithms(int n, int m, std::mt19937& rng) {
    std::vector<int> sorted(n), other(m), out(2 * (n + m) + 2), out2(out.size());
    std::iota(sorted.begin(), sorted.end(), 0);
    std::iota(other.begin(), other.end(), n / 3);
    std::vector<int> mixed = sorted, all = sorted;
    std::shuffle(mixed.begin(), mixed.end(), rng);
    all.insert(all.end(), other.begin(), other.end());
    const auto b = sorted.begin(), e = sorted.end(), b2 = other.begin(), e2 = other.end(), o = out.begin();
    const std::vector<int> small(mixed.begin(), mixed.begin() + std::min(n, 40)); // For the quadratic ones.
    std::vector<int> w;
    const auto fresh = [&]() -> std::vector<int>& { return w = mixed; };
    const long N = n, M = m, both = N + M;

    // Looking, without order.
    BOTH_EXACTLY(N - 1, adjacent_find, b, e, same);
    BOTH_EXACTLY(N, any_of, b, e, never);
    BOTH_EXACTLY(N, none_of, b, e, never);
    BOTH_EXACTLY(1, all_of, b, e, never);
    BOTH_EXACTLY(N, find_if, b, e, never);
    BOTH_EXACTLY(1, find_if_not, b, e, never);
    BOTH_EXACTLY(N, count_if, b, e, odd);
    AT_MOST(N, vibes::equal(b, e, b, same));
    BOTH_AT_MOST(N, equal, b, e, b, e, same);
    BOTH_EXACTLY(0, equal, b, e, b, e - 1, same);
    AT_MOST(N, vibes::mismatch(b, e, b, same));
    BOTH_AT_MOST(N * M, search, b, e, b2, e2, same);
    if (M <= N) AT_MOST(M * (N - M + 1), vibes::find_end(b, e, b2, e2, same));
    BOTH_AT_MOST(N * M, find_first_of, b, e, b2, e2, same);
    BOTH_AT_MOST(N, search_n, b, e, 3, 1, same);
    AT_MOST(small.size() * small.size() * 3, (void)vibes::is_permutation(small.begin(), small.end(), small.rbegin(), same));
    EXACTLY(small.size(), (void)vibes::is_permutation(small.begin(), small.end(), small.begin(), same));
    BOTH_EXACTLY(N, for_each, b, e, never);
    BOTH_EXACTLY(N, for_each_n, b, n, never);
    BOTH_AT_MOST(2 * N, lexicographical_compare, b, e, b, e, less);

    // Writing.
    BOTH_EXACTLY(N, transform, b, e, o, twice);
    EXACTLY(N, vibes::transform(b, e, b, o, plus));
    BOTH_EXACTLY(N, generate, o, o + n, [] { ++calls; return 1; });
    BOTH_EXACTLY(N, generate_n, o, n, [] { ++calls; return 1; });
    BOTH_EXACTLY(N, copy_if, b, e, o, odd);
    BOTH_EXACTLY(N, remove_copy_if, b, e, o, odd);
    MIXED_EXACTLY(N, remove_if, w.begin(), w.end(), odd);
    MIXED_EXACTLY(N, replace_if, w.begin(), w.end(), odd, 1);
    BOTH_EXACTLY(N, replace_copy_if, b, e, o, odd, 1);
    MIXED_EXACTLY(N - 1, unique, w.begin(), w.end(), same);
    BOTH_EXACTLY(N - 1, unique_copy, b, e, o, same);
    MIXED_EXACTLY(N, partition, w.begin(), w.end(), odd);
    MIXED_EXACTLY(N, stable_partition, w.begin(), w.end(), odd);
    BOTH_EXACTLY(N, partition_copy, b, e, o, out2.begin(), odd);
    BOTH_AT_MOST(N, is_partitioned, b, e, odd);
    BOTH_AT_MOST(log(n) + 1, partition_point, b, e, [&](int x) { ++calls; return x < n / 2; });

    // Sorted input.
    BOTH_AT_MOST(N, is_sorted, b, e, less);
    BOTH_AT_MOST(N, is_sorted_until, b, e, less);
    BOTH_AT_MOST(log(n) + 1, lower_bound, b, e, n / 2, less);
    BOTH_AT_MOST(log(n) + 1, upper_bound, b, e, n / 2, less);
    BOTH_AT_MOST(2 * log(n) + 2, equal_range, b, e, n / 2, less);
    BOTH_AT_MOST(log(n) + 2, binary_search, b, e, n / 2, less);
    BOTH_AT_MOST(both - 1, merge, b, e, b2, e2, o, less);
    AT_MOST(both - 1, w = all; vibes::inplace_merge(w.begin(), w.begin() + n, w.end(), less));
    BOTH_AT_MOST(2 * both - 1, includes, b, e, b2, e2, less);
    BOTH_AT_MOST(2 * both - 1, set_union, b, e, b2, e2, o, less);
    BOTH_AT_MOST(2 * both - 1, set_intersection, b, e, b2, e2, o, less);
    BOTH_AT_MOST(2 * both - 1, set_difference, b, e, b2, e2, o, less);
    BOTH_AT_MOST(2 * both - 1, set_symmetric_difference, b, e, b2, e2, o, less);

    // Sorting and picking.
    BOTH_EXACTLY(N - 1, min_element, mixed.begin(), mixed.end(), less);
    BOTH_EXACTLY(N - 1, max_element, mixed.begin(), mixed.end(), less);
    BOTH_AT_MOST(3 * (N - 1) / 2 + minmax_more, minmax_element, mixed.begin(), mixed.end(), less);
    MIXED_AT_MOST(2 * N * log(n) + 20, sort, w.begin(), w.end(), less);
    BOTH_AT_MOST(2 * N * log(n) + 20, sort, w.begin(), w.end(), less); // Sorted already.
    MIXED_AT_MOST(N * log(n) + N + sort_more * N, stable_sort, w.begin(), w.end(), less);
    MIXED_AT_MOST(10 * N + 20, nth_element, w.begin(), w.begin() + n / 2, w.end(), less); // "Linear on average."
    MIXED_AT_MOST(3 * N * log(m + 1) + 20, partial_sort, w.begin(), w.begin() + std::min(n, m), w.end(), less);
    BOTH_AT_MOST(3 * N * log(m + 1) + 20, partial_sort_copy, b, e, o, o + m, less);
    MIXED_AT_MOST(3 * N, make_heap, w.begin(), w.end(), less);
    BOTH_AT_MOST(N, is_heap, w.begin(), w.end(), less);
    BOTH_AT_MOST(N, is_heap_until, w.begin(), w.end(), less);
    BOTH_AT_MOST(2 * log(n), pop_heap, w.begin(), w.end(), less);
    BOTH_AT_MOST(log(n) + 1, push_heap, w.begin(), w.end(), less);
    BOTH_AT_MOST(2 * N * log(n), sort_heap, w.begin(), w.end(), less);
    MIXED_AT_MOST(2 * N, next_permutation, w.begin(), w.end(), less);
    MIXED_AT_MOST(2 * N, prev_permutation, w.begin(), w.end(), less);

    // Numbers.
    EXACTLY(N, vibes::accumulate(b, e, 0L, plus));
    EXACTLY(2 * N, vibes::inner_product(b, e, b, 0L, plus, plus));
    EXACTLY(N - 1, vibes::partial_sum(b, e, o, plus));
    EXACTLY(N - 1, vibes::adjacent_difference(b, e, o, plus));
    AT_MOST(2 * N, vibes::reduce(b, e, 0L, plus));
    AT_MOST(2 * N, vibes::transform_reduce(b, e, 0L, plus, twice));
    AT_MOST(2 * N, vibes::inclusive_scan(b, e, o, plus));
    AT_MOST(2 * N, vibes::exclusive_scan(b, e, o, 0, plus));
    AT_MOST(3 * N, vibes::transform_inclusive_scan(b, e, o, plus, twice));
    AT_MOST(3 * N, vibes::transform_exclusive_scan(b, e, o, 0, plus, twice));

    // Two or three elements, or a list.
    BOTH_EXACTLY(1, min, 1, 2, less);
    BOTH_EXACTLY(1, max, 1, 2, less);
    BOTH_EXACTLY(1, minmax, 1, 2, less);
    BOTH_EXACTLY(4, min, {3, 1, 2, 5, 4}, less);
    BOTH_EXACTLY(4, max, {3, 1, 2, 5, 4}, less);
    BOTH_AT_MOST(7, minmax, {3, 1, 2, 5, 4}, less);
    BOTH_AT_MOST(2, clamp, 5, 1, 3, less);

    // Two calls that take a value, with a comparison that counts.
    struct tallied {
        int v;
        bool operator==(const tallied& o) const { ++calls; return v == o.v; }
    };
    const std::vector<tallied> t(n, {1});
    BOTH_EXACTLY(N, find, t.begin(), t.end(), tallied{2});
    BOTH_EXACTLY(N, count, t.begin(), t.end(), tallied{2});
    AT_MOST(N, (void)vibes::lexicographical_compare_three_way(b, e, b, e, [](int x, int y) { ++calls; return x <=> y; }));

    // Only in ranges.
    AT_MOST(N, (void)vibes::ranges::mismatch(b, e, b, e, same));
    AT_MOST(small.size() * small.size() * 3, (void)vibes::ranges::is_permutation(small.begin(), small.end(), small.rbegin(), small.rend(), same));
    if (M <= N) AT_MOST(M * (N - M + 1), (void)vibes::ranges::find_end(b, e, b2, e2, same));
    AT_MOST(both - 1, w = all; vibes::ranges::inplace_merge(w.begin(), w.begin() + n, w.end(), less));
#if defined(__cpp_lib_ranges_fold)
    EXACTLY(N, (void)vibes::ranges::fold_left(b, e, 0, plus));
    EXACTLY(N, (void)vibes::ranges::fold_left_with_iter(b, e, 0, plus));
    EXACTLY(N, (void)vibes::ranges::fold_right(b, e, 0, plus));
    EXACTLY(N - 1, (void)vibes::ranges::fold_left_first(b, e, plus));
    EXACTLY(N - 1, (void)vibes::ranges::fold_left_first_with_iter(b, e, plus));
    EXACTLY(N - 1, (void)vibes::ranges::fold_right_last(b, e, plus));
#endif
#if defined(__cpp_lib_ranges_contains)
    EXACTLY(N, (void)vibes::ranges::contains(t, tallied{2}));
    AT_MOST(N * M, (void)vibes::ranges::contains_subrange(b, e, b2, e2, same));
#endif
#if defined(__cpp_lib_ranges_find_last)
    AT_MOST(N, vibes::ranges::find_last(t, tallied{2}));
    AT_MOST(N, vibes::ranges::find_last_if(b, e, never));
    AT_MOST(N, vibes::ranges::find_last_if_not(b, e, [](int) { ++calls; return true; }));
#endif
#if __cplusplus > 202002L
    AT_MOST(std::min(N, M), (void)vibes::ranges::starts_with(b, e, b2, e2, same));
    AT_MOST(std::min(N, M), (void)vibes::ranges::ends_with(b, e, b2, e2, same));
#endif

    // Ranges count projections too.
    const auto id = [](int x) { ++calls; return x; };
    const std::ranges::less lt;
    EXACTLY(N, (void)vibes::ranges::count_if(sorted, std::identity{}, id));
    EXACTLY(N - 1, (void)vibes::ranges::max_element(mixed, less));
    AT_MOST(4 * N * log(n) + 40, vibes::ranges::sort(fresh(), lt, id));
    AT_MOST(2 * (N * log(n) + N + sort_more * N), vibes::ranges::stable_sort(fresh(), lt, id));
    AT_MOST(log(n) + 1, (void)vibes::ranges::lower_bound(sorted, n / 2, lt, id));
    AT_MOST(2 * both, vibes::ranges::merge(sorted, other, o, lt, id, id));
    AT_MOST(4 * both, vibes::ranges::set_union(sorted, other, o, lt, id, id));
    EXACTLY(2 * N, vibes::ranges::transform(sorted, o, twice, id));
    EXACTLY(N, vibes::ranges::partition(fresh(), std::identity{}, id));
}

// Counts how often elements are copied or moved. A swap is three moves.
struct counted {
    int v = 0;
    counted() = default;
    counted(int i) : v(i) {}
    counted(const counted& o) : v(o.v) { ++calls; }
    counted& operator=(const counted& o) { v = o.v; ++calls; return *this; }
    friend bool operator==(const counted& a, const counted& b) { return a.v == b.v; }
};

void copies(int n) {
    std::vector<counted> v(n), out(n);
    for (int i = 0; i < n; ++i) v[i].v = i;
    const auto b = v.begin(), e = v.end(), o = out.begin(), half = b + n / 2;
    const long N = n;
    std::mt19937 rng(1);
    BOTH_EXACTLY(N, copy, b, e, o);
    BOTH_EXACTLY(N, copy_n, b, N, o);
    BOTH_EXACTLY(N, copy_backward, b, e, out.end());
    BOTH_EXACTLY(N, move, b, e, o);
    BOTH_EXACTLY(N, move_backward, b, e, out.end());
    BOTH_EXACTLY(N, reverse_copy, b, e, o);
    BOTH_EXACTLY(N, rotate_copy, b, half, e, o);
    BOTH_AT_MOST(N + 1, fill, o, out.end(), counted(1)); // One for the value itself.
    BOTH_AT_MOST(N + 1, fill_n, o, N, counted(1));
    EXACTLY(3 * N, vibes::swap_ranges(b, e, o));
    EXACTLY(3 * N, vibes::ranges::swap_ranges(b, e, o, out.end()));
    BOTH_AT_MOST(3 * (N / 2), reverse, b, e);
    BOTH_AT_MOST(3 * N, rotate, b, half, e);
    BOTH_AT_MOST(3 * N, shuffle, b, e, rng);
    AT_MOST(N, vibes::shift_left(b, e, 1));
    AT_MOST(N, vibes::shift_right(b, e, 1));
#if __cplusplus > 202002L
    AT_MOST(N, vibes::ranges::shift_left(b, e, 1));
    AT_MOST(N, vibes::ranges::shift_right(b, e, 1));
#endif
    BOTH_AT_MOST(N, sample, b, e, o, N / 2, rng);
    BOTH_AT_MOST(N, remove, b, e, counted(3));
    BOTH_AT_MOST(N, remove_copy, b, e, o, counted(3));
    BOTH_AT_MOST(N, replace, b, e, counted(3), counted(4));
    BOTH_AT_MOST(N, replace_copy, b, e, o, counted(3), counted(4));
}

struct compare {
    using is_transparent = void;
    bool operator()(long a, long b) const { ++calls; return a < b; }
};

template<class S>
typename S::value_type element(int k) {
    if constexpr (std::is_same_v<typename S::value_type, int>) return k;
    else return {k, k};
}

template<class S>
void ordered(int n, std::mt19937& rng) {
    std::vector<typename S::value_type> sorted, mixed;
    std::vector<int> order(n);
    std::iota(order.begin(), order.end(), 0);
    for (int i : order) sorted.push_back(element<S>(i * 2));
    std::shuffle(order.begin(), order.end(), rng);
    for (int i : order) mixed.push_back(element<S>(i * 2));
    const double search = log(n + 1) + 6; // Of one key. The standard says O(log n).
    const int hinted = n <= 48 ? 8 : 4; // Small containers search anyway.

    S s;
    AT_MOST(2 * n, s = S(sorted.begin(), sorted.end()));
    AT_MOST(2 * n, s.clear(); s.insert(sorted.begin(), sorted.end()));
    AT_MOST(n * search, s = S(mixed.begin(), mixed.end()));
    for (const int k : {0, n / 2 * 2, n / 2 * 2 + 1, 2 * n}) {
        AT_MOST(search, s.find(k));
        AT_MOST(search, s.contains(k));
        AT_MOST(2 * search, s.count(k));
        AT_MOST(search, s.lower_bound(k));
        AT_MOST(search, s.upper_bound(k));
        AT_MOST(2 * search, s.equal_range(k));
        AT_MOST(search, s.find(static_cast<long>(k)));
        AT_MOST(2 * search, s.count(static_cast<long>(k)));
        if (const int added = k | 1; !s.contains(added)) {
            const auto next = s.lower_bound(added);
            AT_MOST(hinted, s.insert(next, element<S>(added)));
            AT_MOST(2 * search, s.erase(added));
        }
        auto node = s.extract(s.begin());
        AT_MOST(hinted, s.insert(s.begin(), std::move(node)));
    }
    // Not even one: these don't search.
    EXACTLY(0, (void)s.size(); (void)std::distance(s.begin(), s.end()); (void)std::distance(s.rbegin(), s.rend()));
    S t, u;
    EXACTLY(0, t = s);
    EXACTLY(0, u = std::move(t));
    EXACTLY(0, u.swap(t));
    EXACTLY(0, t.erase(t.begin()));
    EXACTLY(0, t.erase(std::next(t.begin(), n / 4), std::next(t.begin(), n / 2)));
    EXACTLY(0, u = S(); u.insert(t.extract(t.begin())));
    EXACTLY(0, t.clear());
    AT_MOST(2 * n, (void)(s == S(s)));

    // Every second element of another container.
    std::vector<typename S::value_type> more;
    for (int i = 0; i < n; ++i) more.push_back(element<S>(i * 4 + 1));
    S o(more.begin(), more.end());
    AT_MOST(n * (search + 2), s.merge(o));
    AT_MOST(search, s.insert(s.extract(s.begin())));
    AT_MOST(n * (search + 2), s.insert(more.begin(), more.end()));
}

struct hash {
    using is_transparent = void;
    std::size_t operator()(long k) const { ++calls; return static_cast<std::size_t>(k) * 0x9e3779b97f4a7c15u; }
};
struct equal {
    using is_transparent = void;
    bool operator()(long a, long b) const { ++calls; return a == b; }
};

// Hash tables have limits on average. Hash calls and comparisons are counted together.
template<class S>
void unordered(int n) {
    std::vector<typename S::value_type> v, more;
    for (int i = 0; i < n; ++i) v.push_back(element<S>(i * 2));
    for (int i = 0; i < n; ++i) more.push_back(element<S>(i * 4 + 1));
    S s;
    AT_MOST(6 * n, s = S(v.begin(), v.end()));
    AT_MOST(6 * n, s.clear(); s.insert(v.begin(), v.end()));
    const auto every = [&](auto f) { for (int i = 0; i < 2 * n; ++i) f(i); }; // Half of them are there.
    AT_MOST(5 * n, every([&](int k) { (void)s.find(k); }));
    AT_MOST(5 * n, every([&](int k) { (void)s.contains(k); }));
    AT_MOST(5 * n, every([&](int k) { (void)s.count(k); }));
    AT_MOST(5 * n, every([&](int k) { (void)s.equal_range(k); }));
    AT_MOST(5 * n, every([&](int k) { (void)s.count(static_cast<long>(k)); }));
    AT_MOST(6 * n, (void)(s == S(s)));
    EXACTLY(0, (void)s.size(); (void)std::distance(s.begin(), s.end()));
    S t, u;
    AT_MOST(3 * n, t = s);
    EXACTLY(0, u = std::move(t));
    EXACTLY(0, u.swap(t));
    AT_MOST(2 * n, t.rehash(8 * n));
    AT_MOST(3 * n, while (!t.empty()) t.erase(t.begin()));
    S o(more.begin(), more.end());
    AT_MOST(6 * n, s.merge(o));
    AT_MOST(4 * n, for (int i = 0; i < n; ++i) u.insert(s.extract(s.begin())));
}

} // namespace

int main() try {
    std::mt19937 rng(1);
    for (const int n : {3, 17, 100, 1000, 30000})
        for (const int m : {1, 20, n}) algorithms(n, m, rng);
    for (const int n : {2, 17, 1000}) copies(n);
    for (const int n : {4, 40, 60, 3000, 100000}) {
        ordered<vibes::set<int, compare>>(n, rng);
        ordered<vibes::multiset<int, compare>>(n, rng);
        ordered<vibes::map<int, int, compare>>(n, rng);
        ordered<vibes::multimap<int, int, compare>>(n, rng);
        unordered<vibes::unordered_set<int, hash, equal>>(n);
        unordered<vibes::unordered_map<int, int, hash, equal>>(n);
    }
    return errors != 0;
} catch (const std::exception& e) { // Without this Windows says nothing about it.
    std::printf("%s\n", e.what());
    return 1;
}
