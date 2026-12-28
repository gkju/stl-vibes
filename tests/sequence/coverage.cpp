// One executable call per public function name in the C++20 inventory.
// The focused differential tests exercise the kernels and their fallbacks.
#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include "check.hpp"

#include <array>
#include <random>

// Restore every precondition after a mutating call. Check the return type
// even for void and for the structured results of the ranges algorithms.
#define CLASSIC(name, ...) do { \
    reset(); \
    static_assert(std::same_as<decltype(vibes::name(__VA_ARGS__)), decltype(std::name(__VA_ARGS__))>); \
    (void)vibes::name(__VA_ARGS__); \
} while (false)
#define RANGE(name, ...) CLASSIC(ranges::name, __VA_ARGS__)
#ifdef __cpp_lib_execution
#define POLICY(name, ...) CLASSIC(name, std::execution::seq, __VA_ARGS__)
#else
#define POLICY(name, ...) ((void)0)
#endif
#define BOTH(name, ...) CLASSIC(name, __VA_ARGS__); RANGE(name, __VA_ARGS__)
#define SCHEDULED(name, ...) CLASSIC(name, __VA_ARGS__); POLICY(name, __VA_ARGS__)
#define ALL(name, ...) BOTH(name, __VA_ARGS__); POLICY(name, __VA_ARGS__)

int main() {
    std::array<int, 4> a{}, b{}, heap{};
    std::array<int, 10> out{};
    auto reset = [&] {
        a = b = {1, 2, 3, 4};
        heap = {9, 6, 5, 2};
        out.fill(0);
    };
    auto i = a.begin(), e = a.end(), j = b.begin(), f = b.end();
    auto o = out.begin();
    auto pred = [](int x) { return x < 3; };
    auto gen = [] { return 1; };
    std::mt19937 rng{42};
    ALL(adjacent_find, i, e);
    ALL(all_of, i, e, pred);
    ALL(any_of, i, e, pred);
    BOTH(binary_search, i, e, 2);
    BOTH(clamp, 2, 1, 4);
    ALL(copy, i, e, o);
    BOTH(copy_backward, i, e, out.end());
    ALL(copy_if, i, e, o, pred);
    ALL(copy_n, i, 3, o);
    ALL(count, i, e, 2);
    ALL(count_if, i, e, pred);
    ALL(equal, i, e, j, f);
    BOTH(equal_range, i, e, 2);
    ALL(fill, i, e, 3);
    ALL(fill_n, i, 3, 0);
    ALL(find, i, e, 3);
    ALL(find_end, i, e, j, f);
    ALL(find_first_of, i, e, j, f);
    ALL(find_if, i, e, pred);
    ALL(find_if_not, i, e, pred);
    ALL(for_each, i, e, pred);
    ALL(for_each_n, i, 2, pred);
    ALL(generate, i, e, gen);
    ALL(generate_n, i, 4, gen);
    ALL(includes, i, e, j, f);
    ALL(inplace_merge, i, i + 2, e);
    ALL(is_heap, i, e);
    ALL(is_heap_until, i, e);
    ALL(is_partitioned, i, e, pred);
    BOTH(is_permutation, i, e, j, f);
    ALL(is_sorted, i, e);
    ALL(is_sorted_until, i, e);
    CLASSIC(iter_swap, i, j);
    ALL(lexicographical_compare, i, e, j, f);
    CLASSIC(lexicographical_compare_three_way, i, e, j, f);
    BOTH(lower_bound, i, e, 2);
    BOTH(make_heap, i, e);
    BOTH(max, 1, 2);
    ALL(max_element, i, e);
    ALL(merge, i, e, j, f, o);
    BOTH(min, 1, 2);
    ALL(min_element, i, e);
    BOTH(minmax, 1, 2);
    ALL(minmax_element, i, e);
    ALL(mismatch, i, e, j, f);
    ALL(move, i, e, o);
    BOTH(move_backward, i, e, out.end());
    BOTH(next_permutation, i, e);
    ALL(none_of, i, e, pred);
    ALL(nth_element, i, i + 2, e);
    ALL(partial_sort, i, i + 2, e);
    ALL(partial_sort_copy, i, e, o, o + 2);
    ALL(partition, i, e, pred);
    ALL(partition_copy, i, e, o, o + 5, pred);
    BOTH(partition_point, i, e, pred);
    BOTH(pop_heap, heap.begin(), heap.end());
    BOTH(prev_permutation, i, e);
    BOTH(push_heap, heap.begin(), heap.end());
    ALL(remove, i, e, 2);
    ALL(remove_copy, i, e, o, 2);
    ALL(remove_copy_if, i, e, o, pred);
    ALL(remove_if, i, e, pred);
    ALL(replace, i, e, 2, 5);
    ALL(replace_copy, i, e, o, 2, 5);
    ALL(replace_copy_if, i, e, o, pred, 5);
    ALL(replace_if, i, e, pred, 5);
    ALL(reverse, i, e);
    ALL(reverse_copy, i, e, o);
    ALL(rotate, i, i + 1, e);
    ALL(rotate_copy, i, i + 1, e, o);
    BOTH(sample, i, e, o, 2, rng);
    ALL(search, i, e, j, f);
    ALL(search_n, i, e, 2, 1);
    ALL(set_difference, i, e, j, f, o);
    ALL(set_intersection, i, e, j, f, o);
    ALL(set_symmetric_difference, i, e, j, f, o);
    ALL(set_union, i, e, j, f, o);
    CLASSIC(shift_left, i, e, 1);
    CLASSIC(shift_right, i, e, 1);
    BOTH(shuffle, i, e, rng);
    ALL(sort, i, e);
    BOTH(sort_heap, heap.begin(), heap.end());
    ALL(stable_partition, i, e, pred);
    ALL(stable_sort, i, e);
    SCHEDULED(swap_ranges, i, e, j);
    RANGE(swap_ranges, i, e, j, f);
    ALL(transform, i, e, o, std::negate<>{});
    ALL(unique, i, e);
    ALL(unique_copy, i, e, o);
    BOTH(upper_bound, i, e, 2);

    CLASSIC(accumulate, i, e, 0);
    SCHEDULED(adjacent_difference, i, e, o);
    SCHEDULED(exclusive_scan, i, e, o, 0);
    CLASSIC(gcd, 10, 4);
    SCHEDULED(inclusive_scan, i, e, o);
    CLASSIC(inner_product, i, e, j, 0);
    CLASSIC(iota, i, e, 0);
    CLASSIC(lcm, 10, 4);
    CLASSIC(midpoint, 4, 8);
    CLASSIC(partial_sum, i, e, o);
    SCHEDULED(reduce, i, e, 0);
    SCHEDULED(transform_exclusive_scan, i, e, o, 0, std::plus<>{}, std::negate<>{});
    SCHEDULED(transform_inclusive_scan, i, e, o, std::plus<>{}, std::negate<>{});
    SCHEDULED(transform_reduce, i, e, j, 0);

#ifdef __cpp_lib_execution
    // Several libraries have only the non-policy overloads of the shifts.
    reset();
    CHECK(vibes::shift_left(std::execution::seq, i, e, 1) == e - 1 && *i == 2);
    CHECK(vibes::shift_right(std::execution::seq, i, e, 1) == i + 1 && i[1] == 2);
    reset();
    CHECK(vibes::find(std::execution::par, i, e, 3) == i + 2);
    CHECK(vibes::count(std::execution::par_unseq, i, e, 2) == 1);
#if __cpp_lib_execution >= 201902L
    CHECK(vibes::reduce(std::execution::unseq, i, e) == 10);
#endif
#endif
}
