#pragma once

#include <ranges>

// Included at the end of algorithm.hpp, after the classic entry points.
namespace vibes::ranges {
namespace impl {

// Use a classic kernel only for a common contiguous range with the same result, or with
// Bits for a whole vector<bool>. Projections, non-common sentinels, and temporary ranges
// needing dangling stay with the host.
//
// The host's own overloads are inherited, so that braces work as in sort(v, {}, &T::name).
// They are const and ours is not. The objects below aren't either, so ours is the better
// match wherever it applies. That holds in constant expressions too, since nothing is read.
// GCC would warn about each one that a program does not use.
template<auto& Standard, auto Kernel, bool Middle = false, bool Bits = false>
struct algorithm : std::remove_cvref_t<decltype(Standard)> {
private:
    // An array and a pointer can also start a range call with a projection.
    // Check the iterator overload before trying the classic kernel's body.
    template<class First, detail::lane_range I, class... A>
        requires std::same_as<std::decay_t<First>, I> && (!Middle) &&
                 std::invocable<decltype(Standard), I, I, A...> &&
                 std::invocable<decltype(Kernel), I, I, A...>
    static constexpr auto run(First&& a, I b, A&&... args) {
        return Kernel(a, b, std::forward<A>(args)...);
    }

    // partial_sort and nth_element put the middle before the sentinel.
    template<class First, class I, class... A>
        requires Middle && (detail::lane_range<I> || (Bits && detail::bit_range<I>)) && std::same_as<std::decay_t<First>, I> &&
                 std::invocable<decltype(Standard), I, I, I, A...> &&
                 std::invocable<decltype(Kernel), I, I, I, A...>
    static constexpr auto run(First&& a, I middle, I b, A&&... args) {
        return Kernel(a, b, middle, std::forward<A>(args)...);
    }

    template<std::ranges::contiguous_range R, class... A>
        requires std::ranges::common_range<R> && detail::lane_range<std::ranges::iterator_t<R>> &&
                 std::invocable<decltype(Kernel), std::ranges::iterator_t<R>, std::ranges::iterator_t<R>, A...>
    static constexpr auto run(R&& r, A&&... args) {
        return Kernel(std::ranges::begin(r), std::ranges::end(r), std::forward<A>(args)...);
    }

#ifdef _LIBCPP_VERSION
    // Its own versions take 2 for true, see find. With any projection but std::identity they use a plain loop.
    template<class First, class S, class T, class P = std::identity>
        requires Bits && detail::bit_range<std::remove_cvref_t<First>>
    static constexpr auto run(First&& a, S b, const T& x, P p = {}) {
        if constexpr (std::same_as<std::remove_cvref_t<First>, S> && std::same_as<P, std::identity>) return Kernel(a, b, x);
        else return Standard(a, b, x, std::ref(p));
    }
    template<std::ranges::range R, class T, class P = std::identity>
        requires Bits && detail::bit_range<std::ranges::iterator_t<R>>
    static constexpr auto run(R&& r, const T& x, P p = {}) {
        return run(std::ranges::begin(r), std::ranges::end(r), x, std::move(p));
    }
#elif VIBES_BIT_VECTOR
    template<class R, class... A>
        requires Bits && std::ranges::common_range<R> && detail::bit_range<std::ranges::iterator_t<R>> &&
                 std::invocable<decltype(Kernel), std::ranges::iterator_t<R>, std::ranges::iterator_t<R>, A...>
    static constexpr auto run(R&& r, A&&... args) {
        return Kernel(std::ranges::begin(r), std::ranges::end(r), std::forward<A>(args)...);
    }
#endif

public:
    using std::remove_cvref_t<decltype(Standard)>::operator();
    template<class... A>
        requires requires(A&&... args) { Standard(std::forward<A>(args)...); } &&
                 requires(A&&... args) { { run(std::forward<A>(args)...) } -> std::same_as<std::invoke_result_t<decltype(Standard), A...>>; }
    constexpr auto operator()(A&&... args) { return run(std::forward<A>(args)...); }
};

// An order of std on numbers. The classic algorithms know these too.
template<class C, class I>
concept known_order = detail::sorting::sorts_up<C, std::iter_value_t<I>> || detail::sorting::sorts_down<C, std::iter_value_t<I>>;
} // namespace impl

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::find,
    [](auto a, auto b, const auto& x) { return vibes::find(a, b, x); }, false, true> find{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::count,
    [](auto a, auto b, const auto& x) { return vibes::count(a, b, x); }, false, true> count{};

#define VIBES_RANGE_PREDICATE(name, supported) \
    [[maybe_unused]] inline constinit impl::algorithm<std::ranges::name, \
        []<class I, class P>(I a, I b, P p) requires detail::supported<I, P> { \
            return vibes::name(a, b, p); \
        }> name{};

VIBES_RANGE_PREDICATE(find_if, bound_comparison)
VIBES_RANGE_PREDICATE(find_if_not, bound_comparison)
VIBES_RANGE_PREDICATE(all_of, bound_comparison)
VIBES_RANGE_PREDICATE(any_of, bound_comparison)
VIBES_RANGE_PREDICATE(none_of, bound_comparison)
VIBES_RANGE_PREDICATE(count_if, block_predicate)
VIBES_RANGE_PREDICATE(is_partitioned, bound_comparison)
VIBES_RANGE_PREDICATE(partition_point, bound_comparison)
#undef VIBES_RANGE_PREDICATE

#define VIBES_RANGE_DEFAULT(name) \
    [[maybe_unused]] inline constinit impl::algorithm<std::ranges::name, \
        [](auto a, auto b) { return vibes::name(a, b); }> name{};

VIBES_RANGE_DEFAULT(adjacent_find)
VIBES_RANGE_DEFAULT(is_sorted)
VIBES_RANGE_DEFAULT(is_sorted_until)
VIBES_RANGE_DEFAULT(is_heap)
VIBES_RANGE_DEFAULT(is_heap_until)
#undef VIBES_RANGE_DEFAULT

#define VIBES_RANGE_ORDER(name) \
    [[maybe_unused]] inline constinit impl::algorithm<std::ranges::name, \
        []<class I, impl::known_order<I> C = std::ranges::less>(I a, I b, C c = {}) { return vibes::name(a, b, c); }> name{};

VIBES_RANGE_ORDER(min_element)
VIBES_RANGE_ORDER(max_element)
#undef VIBES_RANGE_ORDER

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::minmax_element,
    []<class I, impl::known_order<I> C = std::ranges::less>(I a, I b, C c = {}) {
        auto [lo, hi] = vibes::minmax_element(a, b, c);
        return std::ranges::minmax_element_result<I>{lo, hi};
    }> minmax_element{};

// The values themselves. Which of several equal elements it is shows only in the
// sign of a zero, so integers need no position.
namespace impl {
template<int Part, class I>
constexpr auto extremes(I a, I b) {
    using T = std::iter_value_t<I>;
#if VIBES_AVX512
    if constexpr (std::integral<T>) {
        if (detail::use_blocks(a, b)) {
            const auto* p = std::to_address(a);
            const auto n = static_cast<std::size_t>(b - a);
            if constexpr (Part == 2) {
                const auto [lo, hi] = detail::extreme_values<false>(p, n);
                return std::ranges::minmax_result<T>{lo, hi};
            } else {
                const auto best = detail::extreme_lanes<Part == 1, T>(p, n, detail::broadcast(*p));
                return detail::first_lane<T>(detail::spread_extreme<Part == 1, T>(best));
            }
        }
    }
#endif
    if constexpr (Part == 0) return T(*vibes::min_element(a, b));
    else if constexpr (Part == 1) return T(*vibes::max_element(a, b));
    else {
        const auto [lo, hi] = vibes::minmax_element(a, b);
        return std::ranges::minmax_result<T>{*lo, *hi};
    }
}

// Braces do not deduce a forwarding reference. This calls Kernel itself, because calling the operator()
// of its base crashes MSVC 19.52.
template<auto& Standard, auto Kernel>
struct takes_list : algorithm<Standard, Kernel> {
    using algorithm<Standard, Kernel>::operator();
#if !defined(_MSVC_STL_VERSION) || !defined(__clang__) || !defined(__cpp_static_call_operator)
    // With clang-cl the Microsoft STL has static list overloads. They
    // have no implicit object parameter to break the tie with ours.
    template<class T> requires std::invocable<decltype(Standard), std::initializer_list<T>>
    constexpr auto operator()(std::initializer_list<T> list) {
        if constexpr (detail::lane_range<const T*>) return Kernel(list.begin(), list.end());
        else return Standard(list);
    }
#endif
};
} // namespace impl
#define VIBES_RANGE_VALUE(name, part) \
    [[maybe_unused]] inline constinit impl::takes_list<std::ranges::name, \
        [](auto a, auto b) { return impl::extremes<part>(a, b); }> name{};
VIBES_RANGE_VALUE(min, 0)
VIBES_RANGE_VALUE(max, 1)
VIBES_RANGE_VALUE(minmax, 2)
#undef VIBES_RANGE_VALUE

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::lower_bound,
    []<class I, impl::known_order<I> C = std::ranges::less>(I a, I b, const auto& key, C c = {}) { return vibes::lower_bound(a, b, key, c); }> lower_bound{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::upper_bound,
    []<class I, impl::known_order<I> C = std::ranges::less>(I a, I b, const auto& key, C c = {}) { return vibes::upper_bound(a, b, key, c); }> upper_bound{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::equal_range,
    []<class I, impl::known_order<I> C = std::ranges::less>(I a, I b, const auto& key, C c = {}) {
        const auto [lo, hi] = vibes::equal_range(a, b, key, c);
        return std::ranges::subrange(lo, hi);
    }> equal_range{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::binary_search,
    []<class I, impl::known_order<I> C = std::ranges::less>(I a, I b, const auto& key, C c = {}) { return vibes::binary_search(a, b, key, c); }> binary_search{};

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::copy_if,
    []<class I, class O, class P>(I a, I b, O out, P p)
        requires detail::block_predicate<I, P> && detail::same_lanes<I, O> {
        return std::ranges::copy_if_result<I, O>{b, vibes::copy_if(a, b, out, p)};
    }> copy_if{};

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::remove_copy_if,
    []<class I, class O, class P>(I a, I b, O out, P p)
        requires detail::block_predicate<I, P> && detail::same_lanes<I, O> {
        return std::ranges::remove_copy_if_result<I, O>{b, vibes::remove_copy_if(a, b, out, p)};
    }> remove_copy_if{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::remove_copy,
    []<class I, class O>(I a, I b, O out, const auto& x) requires detail::same_lanes<I, O> {
        return std::ranges::remove_copy_result<I, O>{b, vibes::remove_copy(a, b, out, x)};
    }> remove_copy{};

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::replace,
    []<class I, class T>(I a, I b, const T& x, const T& y) {
        vibes::replace(a, b, x, y);
        return b;
    }> replace{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::replace_if,
    []<class I, class P>(I a, I b, P p, const auto& x) requires detail::bound_comparison<I, P> {
        vibes::replace_if(a, b, p, x);
        return b;
    }> replace_if{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::replace_copy,
    []<class I, class O, class T>(I a, I b, O out, const T& x, const T& y) requires detail::same_lanes<I, O> {
        return std::ranges::replace_copy_result<I, O>{b, vibes::replace_copy(a, b, out, x, y)};
    }> replace_copy{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::replace_copy_if,
    []<class I, class O, class P>(I a, I b, O out, P p, const auto& x)
        requires detail::same_lanes<I, O> && detail::bound_comparison<I, P> {
        return std::ranges::replace_copy_if_result<I, O>{b, vibes::replace_copy_if(a, b, out, p, x)};
    }> replace_copy_if{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::unique_copy,
    []<class I, class O>(I a, I b, O out) requires detail::same_lanes<I, O> {
        return std::ranges::unique_copy_result<I, O>{b, vibes::unique_copy(a, b, out)};
    }> unique_copy{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::reverse_copy,
    []<class I, class O>(I a, I b, O out) requires detail::same_lanes<I, O> {
        return std::ranges::reverse_copy_result<I, O>{b, vibes::reverse_copy(a, b, out)};
    }> reverse_copy{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::inplace_merge,
    []<class I>(I a, I b, I m) { vibes::inplace_merge(a, m, b); return b; }, true> inplace_merge{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::rotate,
    []<class I>(I a, I b, I m) { return std::ranges::subrange(vibes::rotate(a, m, b), b); },
    true, VIBES_BIT_VECTOR> rotate{}; // That of libstdc++ loses a bit when it rotates by one.
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::rotate_copy,
    []<class I, class O>(I a, I b, I m, O out) requires detail::same_lanes<I, O> {
        return std::ranges::rotate_copy_result<I, O>{b, vibes::rotate_copy(a, m, b, out)};
    }, true> rotate_copy{};

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::partition_copy,
    []<class I, class O, class J, class P>(I a, I b, O yes, J no, P p)
        requires detail::block_predicate<I, P> && detail::same_lanes<I, O> && detail::same_lanes<I, J> {
        auto [y, n] = vibes::partition_copy(a, b, yes, no, p);
        return std::ranges::partition_copy_result<I, O, J>{b, y, n};
    }> partition_copy{};

#define VIBES_RANGE_SPLIT(name) \
    [[maybe_unused]] inline constinit impl::algorithm<std::ranges::name, \
        []<class I, class P>(I a, I b, P p) requires detail::block_predicate<I, P> { \
            return std::ranges::subrange(vibes::name(a, b, p), b); \
        }> name{};

VIBES_RANGE_SPLIT(partition)
VIBES_RANGE_SPLIT(stable_partition)
VIBES_RANGE_SPLIT(remove_if)
#undef VIBES_RANGE_SPLIT

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::remove,
    [](auto a, auto b, const auto& x) {
        return std::ranges::subrange(vibes::remove(a, b, x), b);
    }> remove{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::unique,
    [](auto a, auto b) { return std::ranges::subrange(vibes::unique(a, b), b); }> unique{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::reverse,
    [](auto a, auto b) { vibes::reverse(a, b); return b; }> reverse{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::fill,
    [](auto a, auto b, const auto& x) { vibes::fill(a, b, x); return b; }> fill{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::sort,
    []<class I, impl::known_order<I> C = std::ranges::less>(I a, I b, C c = {}) { vibes::sort(a, b, c); return b; }> sort{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::stable_sort,
    []<class I, impl::known_order<I> C = std::ranges::less>(I a, I b, C c = {}) { vibes::stable_sort(a, b, c); return b; }> stable_sort{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::partial_sort,
    []<class I, impl::known_order<I> C = std::ranges::less>(I a, I b, I middle, C c = {}) { vibes::partial_sort(a, middle, b, c); return b; }, true> partial_sort{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::nth_element,
    []<class I, impl::known_order<I> C = std::ranges::less>(I a, I b, I nth, C c = {}) { vibes::nth_element(a, nth, b, c); return b; }, true> nth_element{};

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::search_n,
    []<class I>(I a, I b, std::iter_difference_t<I> n, const auto& key) {
        auto i = vibes::search_n(a, b, n, key);
        return std::ranges::subrange(i, i == b || n <= 0 ? i : i + n);
    }> search_n{};

namespace impl {
// Normalise the second input as well. The last argument of a binary
// algorithm can be an output iterator or a projection on the host path.
template<auto Kernel>
struct two_inputs {
    template<class I, class J, class... A>
        requires detail::same_lanes<I, J> && std::invocable<decltype(Kernel), I, I, J, J, A...>
    constexpr auto operator()(I a, I ae, J b, J be, A&&... args) const {
        return Kernel(a, ae, b, be, std::forward<A>(args)...);
    }
    template<class I, std::ranges::contiguous_range S, class... A>
        requires std::ranges::common_range<S> && detail::same_lanes<I, std::ranges::iterator_t<S>> &&
                 std::invocable<decltype(Kernel), I, I, std::ranges::iterator_t<S>, std::ranges::iterator_t<S>, A...>
    constexpr auto operator()(I a, I ae, S&& s, A&&... args) const {
        return Kernel(a, ae, std::ranges::begin(s), std::ranges::end(s), std::forward<A>(args)...);
    }
};
} // namespace impl

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::search, impl::two_inputs<
    [](auto a, auto ae, auto b, auto be) {
        auto i = vibes::search(a, ae, b, be);
        return std::ranges::subrange(i, i == ae ? i : i + (be - b));
    }>{}> search{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::find_end, impl::two_inputs<
    [](auto a, auto ae, auto b, auto be) {
        auto i = vibes::find_end(a, ae, b, be);
        return std::ranges::subrange(i, i == ae ? i : i + (be - b));
    }>{}> find_end{};

#define VIBES_RANGE_BINARY(name) \
    [[maybe_unused]] inline constinit impl::algorithm<std::ranges::name, impl::two_inputs< \
        [](auto a, auto ae, auto b, auto be) { return vibes::name(a, ae, b, be); }>{}> name{};

VIBES_RANGE_BINARY(find_first_of)
#if VIBES_WRONG_BIT_EQUAL
namespace impl {
// Keep the defaulted predicate in both signatures. A forwarding pack
// cannot deduce a bare {} before one or both projections.
struct standard_equal {
    template<std::input_iterator I, std::sentinel_for<I> S, std::input_iterator J, std::sentinel_for<J> E,
             class P = std::ranges::equal_to, class F = std::identity, class G = std::identity>
        requires std::indirectly_comparable<I, J, P, F, G>
    constexpr bool operator()(I a, S ae, J b, E be, P pred = {}, F f = {}, G g = {}) const {
        if constexpr (detail::bit_range<I> && detail::bit_range<J>)
            return std::ranges::equal(std::move(a), std::move(ae), std::move(b), std::move(be),
                                      detail::other_type(pred), std::ref(f), std::ref(g));
        else
            return std::ranges::equal(std::move(a), std::move(ae), std::move(b), std::move(be),
                                      std::move(pred), std::move(f), std::move(g));
    }

    template<std::ranges::input_range R, std::ranges::input_range S, class P = std::ranges::equal_to,
             class F = std::identity, class G = std::identity>
        requires std::indirectly_comparable<std::ranges::iterator_t<R>, std::ranges::iterator_t<S>, P, F, G>
    constexpr bool operator()(R&& r, S&& s, P pred = {}, F f = {}, G g = {}) const {
        if constexpr (detail::bit_range<std::ranges::iterator_t<R>> && detail::bit_range<std::ranges::iterator_t<S>>)
            return std::ranges::equal(r, s, detail::other_type(pred), std::ref(f), std::ref(g));
        else
            return std::ranges::equal(r, s, std::move(pred), std::move(f), std::move(g));
    }
};
inline constexpr standard_equal equal_with_right_bits{};
} // namespace impl
[[maybe_unused]] inline constinit impl::algorithm<impl::equal_with_right_bits, impl::two_inputs<
    [](auto a, auto ae, auto b, auto be) { return vibes::equal(a, ae, b, be); }>{}> equal{};
#else
VIBES_RANGE_BINARY(equal)
#endif
VIBES_RANGE_BINARY(includes)
VIBES_RANGE_BINARY(lexicographical_compare)
#undef VIBES_RANGE_BINARY

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::mismatch, impl::two_inputs<
    []<class I, class J>(I a, I ae, J b, J be) {
        auto [x, y] = vibes::mismatch(a, ae, b, be);
        return std::ranges::mismatch_result<I, J>{x, y};
    }>{}> mismatch{};

#define VIBES_RANGE_MERGE(name) \
    [[maybe_unused]] inline constinit impl::algorithm<std::ranges::name, impl::two_inputs< \
        []<class I, class J, class O>(I a, I ae, J b, J be, O out) requires detail::same_lanes<I, O> { \
            return std::ranges::name##_result<I, J, O>{ae, be, vibes::name(a, ae, b, be, out)}; \
        }>{}> name{};

VIBES_RANGE_MERGE(merge)
VIBES_RANGE_MERGE(set_union)
VIBES_RANGE_MERGE(set_intersection)
VIBES_RANGE_MERGE(set_symmetric_difference)
#undef VIBES_RANGE_MERGE

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::set_difference, impl::two_inputs<
    []<class I, class J, class O>(I a, I ae, J b, J be, O out) requires detail::same_lanes<I, O> {
        return std::ranges::set_difference_result<I, O>{ae, vibes::set_difference(a, ae, b, be, out)};
    }>{}> set_difference{};

[[maybe_unused]] inline constinit impl::algorithm<std::ranges::swap_ranges, impl::two_inputs<
    []<class I, class J>(I a, I ae, J b, J be) {
        const auto n = std::min<std::ptrdiff_t>(ae - a, be - b);
        return std::ranges::swap_ranges_result<I, J>{a + n, vibes::swap_ranges(a, a + n, b)};
    }>{}> swap_ranges{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::partial_sort_copy, impl::two_inputs<
    []<class I, class J>(I a, I ae, J b, J be) {
        return std::ranges::partial_sort_copy_result<I, J>{ae, vibes::partial_sort_copy(a, ae, b, be)};
    }>{}> partial_sort_copy{};

namespace impl {
struct binary_transform_kernel {
    template<class I, class J, class O, class F> requires detail::same_lanes<I, O>
    constexpr auto operator()(I a, I ae, J b, J be, O out, F f) const {
        const auto n = std::min<std::ptrdiff_t>(ae - a, be - b);
        return std::ranges::binary_transform_result<I, J, O>{
            a + n, b + n, vibes::transform(a, a + n, b, out, f)};
    }
};
using binary_transform = two_inputs<binary_transform_kernel{}>;
struct transform : binary_transform {
    using binary_transform::operator();
    template<class I, class O, class F> requires detail::same_lanes<I, O> && std::invocable<F&, std::iter_reference_t<I>>
    constexpr auto operator()(I a, I b, O out, F f) const {
        return std::ranges::unary_transform_result<I, O>{b, vibes::transform(a, b, out, f)};
    }
};
} // namespace impl
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::transform, impl::transform{}> transform{};

// Preserve host result types, including borrowed iterators and conversions.
using std::ranges::binary_transform_result;
using std::ranges::clamp;
using std::ranges::copy;
using std::ranges::copy_backward;
using std::ranges::copy_backward_result;
using std::ranges::copy_if_result;
using std::ranges::copy_n;
using std::ranges::copy_n_result;
using std::ranges::copy_result;
using std::ranges::fill_n;
using std::ranges::for_each;
using std::ranges::for_each_n;
using std::ranges::for_each_n_result;
using std::ranges::for_each_result;
using std::ranges::generate;
using std::ranges::generate_n;
using std::ranges::in_found_result;
using std::ranges::in_fun_result;
using std::ranges::in_in_out_result;
using std::ranges::in_in_result;
using std::ranges::in_out_out_result;
using std::ranges::in_out_result;
using std::ranges::is_permutation;
using std::ranges::make_heap;
using std::ranges::merge_result;
using std::ranges::min_max_result;
using std::ranges::minmax_element_result;
using std::ranges::minmax_result;
using std::ranges::mismatch_result;
using std::ranges::move;
using std::ranges::move_backward;
using std::ranges::move_backward_result;
using std::ranges::move_result;
using std::ranges::next_permutation;
using std::ranges::next_permutation_result;
using std::ranges::partial_sort_copy_result;
using std::ranges::partition_copy_result;
using std::ranges::pop_heap;
using std::ranges::prev_permutation;
using std::ranges::prev_permutation_result;
using std::ranges::push_heap;
using std::ranges::remove_copy_if_result;
using std::ranges::remove_copy_result;
using std::ranges::replace_copy_if_result;
using std::ranges::replace_copy_result;
using std::ranges::reverse_copy_result;
using std::ranges::rotate_copy_result;
using std::ranges::sample;
using std::ranges::set_difference_result;
using std::ranges::set_intersection_result;
using std::ranges::set_symmetric_difference_result;
using std::ranges::set_union_result;
using std::ranges::shuffle;
using std::ranges::sort_heap;
using std::ranges::swap_ranges_result;
using std::ranges::unary_transform_result;
using std::ranges::unique_copy_result;

#ifdef __cpp_lib_ranges_contains
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::contains,
    [](auto a, auto b, const auto& x) { return vibes::find(a, b, x) != b; }, false, true> contains{};
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::contains_subrange, impl::two_inputs<
    [](auto a, auto ae, auto b, auto be) { return b == be || vibes::search(a, ae, b, be) != ae; }>{}> contains_subrange{};
#endif
#ifdef __cpp_lib_ranges_find_last
[[maybe_unused]] inline constinit impl::algorithm<std::ranges::find_last,
    []<class I>(I a, I b, const auto& x) {
        const auto rend = std::reverse_iterator(a);
        const auto i = vibes::find(std::reverse_iterator(b), rend, x);
        return std::ranges::subrange(i == rend ? b : std::prev(i.base()), b);
    }> find_last{};
using std::ranges::find_last_if;
using std::ranges::find_last_if_not;
#endif
#ifdef __cpp_lib_ranges_fold
using std::ranges::fold_left;
using std::ranges::fold_left_first;
using std::ranges::fold_left_first_with_iter;
using std::ranges::fold_left_first_with_iter_result;
using std::ranges::fold_left_with_iter;
using std::ranges::fold_left_with_iter_result;
using std::ranges::fold_right;
using std::ranges::fold_right_last;
using std::ranges::in_value_result;
#elif defined(_LIBCPP_VERSION) && _LIBCPP_VERSION >= 210000 && __cplusplus > 202002L
// libc++ 21 provides these two left folds before the complete C++23 set.
using std::ranges::fold_left;
using std::ranges::fold_left_with_iter;
using std::ranges::fold_left_with_iter_result;
using std::ranges::in_value_result;
#endif
#if __cplusplus > 202002L || (defined(_MSVC_LANG) && _MSVC_LANG > 202002L)
#if defined(__cpp_lib_ranges_starts_ends_with) && !VIBES_WRONG_BIT_EQUAL
using std::ranges::starts_with;
using std::ranges::ends_with;
#else
// The C++23 prefix/suffix operations are still missing on some hosts, and the suffix is wrong for bits where equal is.
// A suffix needs the lengths, so a single-pass source must be sized.
namespace impl {
template<bool Suffix>
struct boundary_match {
    template<std::input_iterator I, std::sentinel_for<I> S, std::input_iterator J, std::sentinel_for<J> E,
             class Pred = std::ranges::equal_to, class P = std::identity, class Q = std::identity>
        requires std::indirectly_comparable<I, J, Pred, P, Q> &&
                 (!Suffix || ((std::forward_iterator<I> || std::sized_sentinel_for<S, I>) &&
                              (std::forward_iterator<J> || std::sized_sentinel_for<E, J>)))
    constexpr bool operator()(I a, S ae, J b, E be, Pred pred = {}, P p = {}, Q q = {}) const {
        if constexpr (Suffix) {
            const auto n = std::ranges::distance(a, ae);
            const auto m = std::ranges::distance(b, be);
            if (n < m) return false;
            std::ranges::advance(a, n - m);
        }
        if constexpr (std::same_as<Pred, std::ranges::equal_to> && std::same_as<P, std::identity> &&
                      std::same_as<Q, std::identity>)
            return vibes::ranges::mismatch(std::move(a), ae, std::move(b), be).in2 == be;
        else
            return std::ranges::mismatch(std::move(a), ae, std::move(b), be, std::move(pred),
                                         std::move(p), std::move(q)).in2 == be;
    }

    template<std::ranges::input_range R, std::ranges::input_range S, class Pred = std::ranges::equal_to,
             class P = std::identity, class Q = std::identity>
        requires std::indirectly_comparable<std::ranges::iterator_t<R>, std::ranges::iterator_t<S>, Pred, P, Q> &&
                 (!Suffix || ((std::ranges::forward_range<R> || std::ranges::sized_range<R>) &&
                              (std::ranges::forward_range<S> || std::ranges::sized_range<S>)))
    constexpr bool operator()(R&& r, S&& s, Pred pred = {}, P p = {}, Q q = {}) const {
        if constexpr (Suffix) {
            const auto n = std::ranges::distance(r);
            const auto m = std::ranges::distance(s);
            if (n < m) return false;
            auto a = std::ranges::begin(r);
            std::ranges::advance(a, n - m);
            return boundary_match<false>{}(std::move(a), std::ranges::end(r), std::ranges::begin(s),
                                           std::ranges::end(s), std::move(pred), std::move(p), std::move(q));
        } else {
            return (*this)(std::ranges::begin(r), std::ranges::end(r), std::ranges::begin(s),
                           std::ranges::end(s), std::move(pred), std::move(p), std::move(q));
        }
    }
};
} // namespace impl
inline constexpr impl::boundary_match<false> starts_with{};
inline constexpr impl::boundary_match<true> ends_with{};
#endif

#if defined(__cpp_lib_shift) && __cpp_lib_shift >= 202202L
using std::ranges::shift_left;
using std::ranges::shift_right;
#else
namespace impl {
template<bool Right>
struct shift {
    template<std::permutable I, std::sentinel_for<I> S>
    constexpr std::ranges::subrange<I> operator()(I first, S last, std::iter_difference_t<I> n) const {
        auto end = std::ranges::next(first, last);
        if constexpr (Right) return {vibes::shift_right(first, end, n), end};
        else return {first, vibes::shift_left(first, end, n)};
    }

    template<std::ranges::forward_range R> requires std::permutable<std::ranges::iterator_t<R>>
    constexpr std::ranges::borrowed_subrange_t<R> operator()(R&& r, std::ranges::range_difference_t<R> n) const {
        return (*this)(std::ranges::begin(r), std::ranges::end(r), n);
    }
};
} // namespace impl
inline constexpr impl::shift<false> shift_left{};
inline constexpr impl::shift<true> shift_right{};
#endif
#endif
} // namespace vibes::ranges
