// The same calls on std::priority_queue and on ours, with the same answers.
#include <vibes/priority_queue.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <forward_list>
#include <limits>
#include <memory>
#include <memory_resource>
#include <queue>
#include <random>
#include <ranges>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #__VA_ARGS__); \
            std::_Exit(1); \
        } \
    } while (false)

namespace {

std::mt19937_64 rng(1979);
std::uint64_t below(std::uint64_t n) { return rng() % n; }

// ---- Keys. 'kind' picks random ones, few different ones, and extreme ones. ----

template<class T> struct maker;
template<class T> requires std::integral<T>
struct maker<T> {
    static T make(int kind) {
        using lim = std::numeric_limits<T>;
        if (kind == 0) return static_cast<T>(rng());
        if (kind == 1) return static_cast<T>(below(5));
        const T edge[] = {lim::min(), lim::max(), T(0), T(1), static_cast<T>(lim::max() - 1), static_cast<T>(lim::min() + 1)};
        return edge[below(6)];
    }
};
template<class T> requires std::floating_point<T>
struct maker<T> {
    static T make(int kind) {
        using lim = std::numeric_limits<T>;
        if (kind == 0) return static_cast<T>(static_cast<double>(rng()) - 9e18);
        if (kind == 1) return static_cast<T>(static_cast<int>(below(5)) - 2) / 2;
        const T edge[] = {-lim::infinity(), lim::infinity(), lim::max(), lim::lowest(), lim::min(), lim::denorm_min(),
                          -lim::denorm_min(), T(0), -T(0), T(0), -T(0), -lim::min()};
        return edge[below(12)];
    }
};
int objects[100];
template<> struct maker<int*> {
    static int* make(int kind) { return kind == 2 ? nullptr : objects + below(kind == 1 ? 3 : 100); }
};
template<class A, class B> struct maker<std::pair<A, B>> {
    static std::pair<A, B> make(int kind) { return {maker<A>::make(kind), maker<B>::make(static_cast<int>(below(3)))}; }
};
template<class... Part> struct maker<std::tuple<Part...>> {
    static std::tuple<Part...> make(int kind) { return {maker<Part>::make(below(2) ? kind : static_cast<int>(below(3)))...}; }
};
template<class T, std::size_t N> struct maker<std::array<T, N>> {
    static std::array<T, N> make(int kind) {
        std::array<T, N> a;
        for (auto& x : a) x = maker<T>::make(kind);
        return a;
    }
};
template<> struct maker<std::string> {
    static std::string make(int kind) { return std::string(below(30), 'a') + std::to_string(kind == 1 ? below(5) : rng()); }
};
template<> struct maker<std::shared_ptr<int>> {
    static std::shared_ptr<int> make(int) { return std::make_shared<int>(static_cast<int>(below(50))); }
};
struct event { // Many events are equal but not the same.
    double time;
    int id;
    bool operator<(const event& o) const { return time > o.time; }
    bool operator==(const event&) const = default;
};
template<> struct maker<event> { static event make(int kind) { return {maker<double>::make(kind), static_cast<int>(rng())}; } };

// ---- The queues ----

template<class T, class Compare, class Container = std::vector<T>>
void check_same(std::priority_queue<T, Container, Compare>& a, vibes::priority_queue<T, Container, Compare>& b) {
    CHECK(a.size() == b.size() && a.empty() == b.empty());
    if (!a.empty()) CHECK(a.top() == b.top());
}
template<class A, class B>
void check_drain(A a, B b) {
    for (; !a.empty(); a.pop(), b.pop()) CHECK(!b.empty() && a.size() == b.size() && a.top() == b.top());
    CHECK(b.empty() && b.size() == 0);
}

template<class T, class Compare, class Container = std::vector<T>>
void random_calls(int steps) {
    using std_queue = std::priority_queue<T, Container, Compare>;
    using our_queue = vibes::priority_queue<T, Container, Compare>;
    for (int kind = 0; kind < 4; ++kind) {
        std_queue a;
        our_queue b;
        const auto make = [&] { return maker<T>::make(kind == 3 ? static_cast<int>(below(3)) : kind); };
        for (int phase = 0; phase < 30; ++phase) {
            const auto pushes = below(101);
            const auto length = std::uint64_t{1} << below(12);
            const bool climbs = below(3) == 0; // Only pushes what comes after the first element.
            for (std::uint64_t i = 0; i < length; ++i) {
                if (a.empty() || below(100) < pushes) {
                    auto x = make();
                    if (climbs && !a.empty())
                        for (int tries = 0; tries < 5 && Compare{}(a.top(), x); ++tries) x = make();
                    if (i % 3 == 0) { a.push(x); b.push(x); }
                    else if (i % 3 == 1) { a.emplace(x); b.emplace(x); }
                    else { auto y = x; a.push(std::move(x)); b.push(std::move(y)); }
                } else {
                    a.pop();
                    b.pop();
                }
                check_same(a, b);
            }
            if (phase % 3 == 0) {
                check_drain(a, b);
                our_queue copy(b), assigned;
                assigned.push(make());
                assigned = b;
                our_queue moved(std::move(copy));
                CHECK(copy.empty() && copy.size() == 0);
                copy.push(a.empty() ? make() : a.top()); // A queue can be used again after it was moved from.
                CHECK(copy.size() == 1);
                copy = std::move(moved);
                check_drain(a, copy);
                check_drain(a, assigned);
                swap(assigned, moved);
                check_drain(a, moved);
                assigned.swap(b);
                b = std::move(assigned);
                auto& self = b;
                b = self;
                check_same(a, b);
            }
        }
        steps -= 1;
    }
    // Every size around the ones at which something changes, from a range and by pushing.
    for (std::size_t n = 0; n < 300; n += n < 140 ? 1 : 13) {
        std::vector<T> in(n);
        for (auto&& x : in) x = maker<T>::make(static_cast<int>(below(3)));
        std_queue a(in.begin(), in.end()), pushed;
        our_queue b(in.begin(), in.end()), c;
        for (const auto& x : in) { c.push(x); pushed.push(x); }
        check_same(a, b);
        check_drain(a, b);
        check_drain(pushed, c);
        check_drain(pushed, our_queue(c));
        // After a few pops the front is partly used.
        for (std::size_t k = 0; k < n / 3; ++k) { pushed.pop(); c.pop(); }
        check_drain(pushed, our_queue(c));
    }
    {
        std::vector<T> in(static_cast<std::size_t>(steps) * 10000);
        for (auto&& x : in) x = maker<T>::make(0);
        check_drain(std_queue(in.begin(), in.end()), our_queue(in.begin(), in.end()));
        std_queue a;
        our_queue b;
        for (const auto& x : in) { a.push(x); b.push(x); }
        check_drain(a, b);
    }
}
template<class T>
void both_orders(int steps = 6) {
    random_calls<T, std::less<T>>(steps);
    random_calls<T, std::greater<>>(steps);
}

template<class T, class Compare, class Container = std::vector<T>>
constexpr bool is_vector =
#if VIBES_VECTOR_QUEUE
    std::is_base_of_v<vibes::detail::queue::vector_queue<T, Container, Compare>, vibes::priority_queue<T, Container, Compare>>;
constexpr bool with_vectors = true;
#else
    false;
constexpr bool with_vectors = false;
#endif

struct by_first {
    bool operator()(const std::pair<int, int>& a, const std::pair<int, int>& b) const { return a.first > b.first; }
};
struct backwards { // An order that is chosen when the program runs.
    bool down = false;
    bool operator()(int a, int b) const { return down ? b < a : a < b; }
};

// ---- The interface ----

template<class T, class Compare>
void interface() {
    using queue = vibes::priority_queue<T, std::vector<T>, Compare>;
    using other = std::priority_queue<T, std::vector<T>, Compare>;
    static_assert(std::same_as<typename queue::value_type, T> && std::same_as<typename queue::container_type, std::vector<T>>);
    static_assert(std::same_as<typename queue::value_compare, Compare> && std::same_as<typename queue::size_type, std::size_t>);
    static_assert(std::same_as<typename queue::const_reference, const T&> && std::same_as<typename queue::reference, T&>);
    static_assert(std::same_as<decltype(std::declval<const queue&>().top()), const T&>);
    static_assert(std::is_nothrow_move_constructible_v<queue> && std::is_nothrow_move_assignable_v<queue>);
    static_assert(!std::is_convertible_v<Compare, queue> && std::uses_allocator_v<queue, std::allocator<T>>);
    static_assert(!std::is_constructible_v<queue, int, int>);
    std::vector<T> in(100), more(70);
    for (auto&& x : in) x = maker<T>::make(1);
    for (auto&& x : more) x = maker<T>::make(1);
    const std::allocator<T> alloc;
    const Compare compare;
    const auto first = more.begin(), last = more.end();
    const other all(first, last, compare, in), one(compare, in), range(first, last);
    check_drain(other(), queue(compare));
    check_drain(other(), queue(alloc));
    check_drain(other(), queue(compare, alloc));
    check_drain(one, queue(compare, in));
    check_drain(one, queue(compare, std::vector<T>(in)));
    check_drain(one, queue(compare, in, alloc));
    check_drain(one, queue(compare, std::vector<T>(in), alloc));
    check_drain(range, queue(first, last));
    check_drain(range, queue(first, last, compare));
    check_drain(range, queue(first, last, alloc));
    check_drain(range, queue(first, last, compare, alloc));
    check_drain(all, queue(first, last, compare, in));
    check_drain(all, queue(first, last, compare, std::vector<T>(in)));
    check_drain(all, queue(first, last, compare, in, alloc));
    check_drain(all, queue(first, last, compare, std::vector<T>(in), alloc));
    queue q(first, last);
    check_drain(range, queue(q, alloc));
    check_drain(range, queue(std::move(q), alloc));
    const std::forward_list<T> list(more.begin(), more.end());
    check_drain(range, queue(list.begin(), list.end()));
#ifdef __cpp_lib_containers_ranges
    other expected_push(compare, in);
    expected_push.push_range(more);
    queue pushed(compare, in);
    pushed.push_range(more);
    check_drain(expected_push, pushed);
    queue filled;
    filled.push_range(list);
    check_drain(range, filled);
    check_drain(range, queue(std::from_range, more));
    check_drain(range, queue(std::from_range, more, compare));
    check_drain(range, queue(std::from_range, more, compare, alloc));
    check_drain(range, queue(std::from_range, more, alloc));
#endif
    // Many queues in one container, most of them tiny.
    std::vector<queue> many(200);
    std::vector<other> expected(200);
    for (int i = 0; i < 3000; ++i) {
        const auto k = below(1 + below(200));
        const auto x = maker<T>::make(0);
        many[k].push(x);
        expected[k].push(x);
    }
    many.resize(400);
    for (std::size_t i = 0; i < 200; ++i) check_drain(expected[i], many[i]);
}

void deduction() {
    const std::vector<int> v{3, 1, 2};
    vibes::priority_queue a(std::less<int>{}, v);
    static_assert(std::same_as<decltype(a), vibes::priority_queue<int>>);
    vibes::priority_queue b(v.begin(), v.end());
    static_assert(std::same_as<decltype(b), vibes::priority_queue<int>>);
    vibes::priority_queue c(v.begin(), v.end(), std::greater<>{});
    static_assert(std::same_as<decltype(c), vibes::priority_queue<int, std::vector<int>, std::greater<>>>);
    vibes::priority_queue d(v.begin(), v.end(), std::greater<>{}, std::deque<int>{});
    static_assert(std::same_as<decltype(d), vibes::priority_queue<int, std::deque<int>, std::greater<>>>);
    vibes::priority_queue e(v.begin(), v.end(), std::allocator<int>{});
    static_assert(std::same_as<decltype(e), vibes::priority_queue<int>>);
    vibes::priority_queue f(b);
    static_assert(std::same_as<decltype(f), vibes::priority_queue<int>>);
    vibes::priority_queue g(std::less<int>{}, v, std::allocator<int>{});
    static_assert(std::same_as<decltype(g), vibes::priority_queue<int>>);
    CHECK(a.top() == 3 && b.top() == 3 && c.top() == 1 && d.top() == 1 && e.top() == 3 && f.top() == 3 && g.top() == 3);
    std::istringstream words("5 9 7");
    vibes::priority_queue h{std::istream_iterator<int>(words), std::istream_iterator<int>()};
    CHECK(h.size() == 3 && h.top() == 9);
}

// Nothing is lost when an element becomes a code: -0.0 keeps its sign, and a NaN its bits.
void exact_floats() {
    const auto count = [](auto queue, auto get) {
        int minus = 0;
        for (; !queue.empty(); queue.pop()) minus += std::signbit(get(queue.top()));
        return minus;
    };
    vibes::priority_queue<double> a;
    vibes::priority_queue<std::pair<float, int>> b;
    vibes::priority_queue<std::pair<double, double>> c;
    for (int i = 0; i < 300; ++i) {
        const double zero = i % 3 ? 0.0 : -0.0;
        a.push(zero);
        b.push({static_cast<float>(zero), i});
        c.push({zero, 0.0 * i});
    }
    CHECK(count(a, [](double x) { return x; }) == 100);
    CHECK(count(c, [](const auto& x) { return x.first; }) == 100);
    for (int i = 299; i >= 0; --i, b.pop()) CHECK(b.top().second == i && std::signbit(b.top().first) == (i % 3 == 0));
    if constexpr (is_vector<double, std::less<double>>) {
        const auto nan = std::bit_cast<double>(std::uint64_t{0x7ff8000000abcdef});
        a = {};
        a.push(1);
        a.push(nan);
        a.push(2);
        CHECK(std::bit_cast<std::uint64_t>(a.top()) == 0x7ff8000000abcdef);
        a.pop();
        CHECK(a.top() == 2);
    }
}

void which_are_vectors() {
    static_assert(is_vector<int, std::less<int>> == with_vectors);
    static_assert(is_vector<int, std::greater<>> == with_vectors);
    static_assert(is_vector<int, std::ranges::greater> == with_vectors);
    static_assert(is_vector<std::pair<long, int>, std::greater<std::pair<long, int>>> == with_vectors);
    static_assert(is_vector<std::pair<int, std::pair<int, int>>, std::greater<>> == with_vectors);
    static_assert(is_vector<std::tuple<double, int, short, char, bool>, std::less<>> == with_vectors);
    static_assert(is_vector<std::pair<double, int*>, std::less<>> == with_vectors);
    static_assert(is_vector<std::array<int, 4>, std::less<>> == with_vectors);
    static_assert(!is_vector<std::array<int, 5>, std::less<>>);
    static_assert(!is_vector<std::pair<const int, int>, std::less<>>);
    static_assert(!is_vector<std::pair<int&, int>, std::less<>>);
    static_assert(!is_vector<long double, std::less<>>);
    static_assert(!is_vector<int, std::less<long>>); // It compares other numbers.
    static_assert(!is_vector<int, std::less<int>, std::deque<int>>);
    static_assert(!is_vector<int, std::less<int>, std::pmr::vector<int>>);
    static_assert(!is_vector<std::pair<int, int>, by_first>);
    static_assert(!is_vector<std::string, std::less<>>);
}

// An order that the program gives to pairs with pointers to its own type.
struct job { int due; };
struct task { int due; };
struct step { int due; };
bool operator<(const std::pair<job*, int>& a, const std::pair<job*, int>& b) { return a.first->due < b.first->due; }
[[maybe_unused]] std::strong_ordering operator<=>(const std::tuple<task*, int>& a, const std::tuple<task*, int>& b) { return std::get<0>(a)->due <=> std::get<0>(b)->due; }
void own_orders() {
    static_assert(!is_vector<std::pair<job*, int>, std::less<>>);
    static_assert(!is_vector<std::pair<int, std::pair<job*, int>>, std::less<>>);
    static_assert(!is_vector<std::tuple<task*, int>, std::greater<>>);
    static_assert(!is_vector<step*, std::less<step*>>); // std::less could be specialised.
    static_assert(is_vector<step*, std::less<>> == with_vectors);
    static_assert(is_vector<std::pair<int, step*>, std::greater<std::pair<int, step*>>> == with_vectors);
    static_assert(is_vector<std::pair<int, job*>, std::greater<>> == with_vectors);
    job jobs[] = {{3}, {1}, {4}, {2}};
    vibes::priority_queue<std::pair<job*, int>> q;
    for (auto& x : jobs) q.push({&x, 0});
    for (int due = 4; due > 0; --due, q.pop()) CHECK(q.top().first->due == due);
}

void failures() {
    using queue = vibes::priority_queue<int>;
    static_assert(!std::is_nothrow_copy_assignable_v<queue>);
#ifdef __cpp_lib_containers_ranges
    queue q;
    int left = 3;
    try {
        q.push_range(std::array{1, 2, 9, 4, 5} | std::views::transform([&](int x) { if (left-- == 0) throw 1; return x; }));
    } catch (int) {}
    CHECK(q.empty());
#endif
}

void plain_queues() {
    // A comparison with a state, and an allocator with one.
    vibes::priority_queue<int, std::vector<int>, backwards> q(backwards{true});
    std::priority_queue<int, std::vector<int>, backwards> p(backwards{true});
    for (int i = 0; i < 1000; ++i) {
        const auto x = static_cast<int>(below(100));
        q.push(x);
        p.push(x);
    }
    check_drain(p, q);
    std::pmr::monotonic_buffer_resource memory;
    vibes::priority_queue<int, std::pmr::vector<int>> r{std::pmr::polymorphic_allocator<int>(&memory)};
    for (int i = 0; i < 100; ++i) r.push(i * 37 % 100);
    for (int i = 99; i >= 0; --i, r.pop()) CHECK(r.top() == i);
    // Elements that can only be moved.
    vibes::priority_queue<std::unique_ptr<int>> u;
    for (int i = 0; i < 50; ++i) u.push(std::make_unique<int>(i));
    auto v = std::move(u);
    CHECK(v.size() == 50);
    while (!v.empty()) v.pop();
}

} // namespace

int main() {
#if VIBES_TEST_PART == 0
    which_are_vectors();
    deduction();
    exact_floats();
    plain_queues();
    own_orders();
    failures();
    interface<int, std::less<int>>();
    interface<std::pair<double, int>, std::greater<>>();
    interface<std::string, std::less<>>();
    interface<event, std::less<event>>();
#elif VIBES_TEST_PART == 1
    both_orders<int>(40);
    both_orders<unsigned>();
    both_orders<signed char>();
    both_orders<bool>();
    both_orders<unsigned short>();
    both_orders<float>();
    both_orders<std::pair<short, unsigned short>>();
#elif VIBES_TEST_PART == 2
    both_orders<long>(40);
    both_orders<unsigned long long>();
    both_orders<double>();
    both_orders<int*>();
    both_orders<std::pair<int, int>>();
    both_orders<std::pair<float, unsigned>>();
    both_orders<std::array<short, 4>>();
#elif VIBES_TEST_PART == 3
    both_orders<std::pair<long, int>>(40);
    both_orders<std::pair<double, int>>();
    both_orders<std::pair<double, double>>();
    both_orders<std::pair<float, std::pair<float, int*>>>();
    both_orders<std::tuple<int, int, int>>();
    both_orders<std::tuple<double, float, short, bool>>();
    both_orders<std::array<long, 2>>();
    both_orders<std::tuple<std::tuple<int>, std::array<float, 3>>>();
#elif VIBES_TEST_PART == 4
    // These have std's order of equal elements too.
    random_calls<event, std::less<event>>(6);
    random_calls<std::pair<int, int>, by_first>(6);
    random_calls<int, std::less<int>, std::deque<int>>(6);
    random_calls<std::string, std::greater<>>(6);
    random_calls<std::shared_ptr<int>, std::less<>>(6);
#endif
    std::puts("ok");
}
