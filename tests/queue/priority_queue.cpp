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
#include <string_view>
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

// Ordered by vibes::by. Equal elements may leave in any order, so == only looks at the key.
// The sum of all ids shows whether every element left once.
struct small { // The key and the id fill 64 bits.
    int id, key;
    bool operator==(const small& o) const { return key == o.key; }
};
struct middle { // 128 bits
    double key;
    float extra;
    int id;
    bool operator==(const middle& o) const { return key == o.key && extra == static_cast<float>(id) && o.extra == static_cast<float>(o.id); }
};
struct large {
    std::string name;
    int id;
    float key;
    bool operator==(const large& o) const { return key == o.key && name == std::to_string(id) + " is a long name" && o.name == std::to_string(o.id) + " is a long name"; }
};
template<> struct maker<small> { static small make(int kind) { return {static_cast<int>(rng()), maker<int>::make(kind)}; } };
template<> struct maker<middle> {
    static middle make(int kind) { const int id = static_cast<int>(rng()); return {maker<double>::make(kind), static_cast<float>(id), id}; }
};
template<> struct maker<large> {
    static large make(int kind) { const int id = static_cast<int>(rng()); return {std::to_string(id) + " is a long name", id, maker<float>::make(kind)}; }
};
struct whole_number { // Its smallest and largest keys look like unused places of the heap.
    std::uint64_t key;
    int id;
    bool operator==(const whole_number& o) const { return key == o.key; }
};
#if VIBES_VECTOR_QUEUE && VIBES_TEST_PART == 5
struct no_prepend : vibes::detail::queue::tuning { static constexpr bool prepends = false; };
void zero_key() {
    using compare = vibes::by<&whole_number::key, std::greater<>>;
    vibes::detail::queue::vector_queue<whole_number, std::vector<whole_number>, compare, no_prepend> q;
    for (int i = 8; i >= 0; --i) q.push({static_cast<std::uint64_t>(i), i + 1});
    CHECK(q.top().key == 0 && q.top().id == 1);
}
#endif
struct key_in_the_middle {
    std::int16_t before;
    std::pair<std::int16_t, std::int16_t> key;
    std::int16_t id;
    bool operator==(const key_in_the_middle& o) const { return key == o.key && before == id && o.before == o.id; }
};
template<> struct maker<whole_number> {
    static whole_number make(int kind) {
        const auto x = rng();
        return {kind == 0 ? x : x % 4 == 0 ? 0 : x % 4 == 1 ? ~std::uint64_t{0} : x % 100, static_cast<int>(rng())};
    }
};
template<> struct maker<key_in_the_middle> {
    static key_in_the_middle make(int kind) {
        const auto id = static_cast<std::int16_t>(rng());
        return {id, {static_cast<std::int16_t>(maker<int>::make(kind)), static_cast<std::int16_t>(rng())}, id};
    }
};
template<class T> std::uint64_t id_of(const T& x) { if constexpr (requires { x.id; }) return static_cast<std::uint64_t>(x.id) * 0x9e3779b97f4a7c15u; else return 0; }

// ---- The queues ----

template<class T, class Compare, class Container = std::vector<T>>
void check_same(std::priority_queue<T, Container, Compare>& a, vibes::priority_queue<T, Container, Compare>& b) {
    CHECK(a.size() == b.size() && a.empty() == b.empty());
    if (!a.empty()) CHECK(a.top() == b.top());
}
// 'ids' is the difference that earlier pops made. Equal elements may have left in another order.
template<class A, class B>
void check_drain(A a, B b, std::uint64_t ids = 0) {
    for (; !a.empty(); a.pop(), b.pop()) {
        CHECK(!b.empty() && a.size() == b.size() && a.top() == b.top());
        ids += id_of(a.top()) - id_of(b.top());
    }
    CHECK(b.empty() && b.size() == 0 && ids == 0);
}

template<class T, class Compare, class Container = std::vector<T>>
void random_calls(int steps) {
    using std_queue = std::priority_queue<T, Container, Compare>;
    using our_queue = vibes::priority_queue<T, Container, Compare>;
    for (int kind = 0; kind < 4; ++kind) {
        std_queue a;
        our_queue b;
        std::uint64_t gone = 0;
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
                    gone += id_of(a.top()) - id_of(b.top());
                    a.pop();
                    b.pop();
                }
                check_same(a, b);
            }
            if (phase % 3 == 0) {
                check_drain(a, b, gone);
                our_queue copy(b), assigned;
                assigned.push(make());
                assigned = b;
                our_queue moved(std::move(copy));
                CHECK(copy.empty() && copy.size() == 0);
                copy.push(a.empty() ? make() : a.top()); // A queue can be used again after it was moved from.
                CHECK(copy.size() == 1);
                copy = std::move(moved);
                check_drain(a, copy, gone);
                check_drain(a, assigned, gone);
                swap(assigned, moved);
                check_drain(a, moved, gone);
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
        std::uint64_t gone = 0;
        for (std::size_t k = 0; k < n / 3; ++k) { gone += id_of(pushed.top()) - id_of(c.top()); pushed.pop(); c.pop(); }
        check_drain(pushed, our_queue(c), gone);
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
#ifdef __cpp_lib_containers_ranges
    using queue = vibes::priority_queue<int>;
    static_assert(std::constructible_from<queue, std::from_range_t, std::vector<short>>);
    static_assert(!std::constructible_from<queue, std::from_range_t, std::vector<std::string>>);
    const auto accepts = []<class R>(R&& r) { return requires(queue& q) { q.push_range(r); }; };
    static_assert(accepts(v) && !accepts(std::vector<std::string>{}));
#endif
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
    CHECK(vibes::priority_queue(v.begin(), v.end(), {}).top() == 3);
    CHECK(vibes::priority_queue(v.begin(), v.end(), {}, {}).top() == 3);
    struct throws { operator std::allocator<int>() const { throw 1; } };
    try { vibes::priority_queue<int> q(v.begin(), v.end(), throws{}); CHECK(false); } catch (int) {}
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

// ---- vibes::by ----

struct only_moves { long key; std::unique_ptr<int> value; };
void by_a_part() {
    using std::greater, vibes::by;
    static_assert(is_vector<small, by<&small::key>> == with_vectors);
    static_assert(is_vector<large, by<&large::key, greater<>>> == with_vectors);
    static_assert(is_vector<large, by<[](const large& x) { return std::pair(x.key, short(x.id)); }>> == with_vectors);
    static_assert(!is_vector<large, by<&large::name>>); // The key is not a number.
    static_assert(!is_vector<large, by<&large::key, backwards>>);
    static_assert(!is_vector<large, by<[](const large& x) { return std::pair(x.key, long(x.id)); }>>); // The key is too long.
    struct entry {
        int key, id;
        entry() { throw 1; }
        entry(int k, int v) : key(k), id(v) {}
        entry(const entry&) = default;
        entry& operator=(entry&&) = default;
        void operator&() const = delete;
    };
    vibes::priority_queue<entry, std::vector<entry>, by<&entry::key>> entries;
    entries.emplace(5, 6);
    auto copy = entries;
    auto more = std::move(copy);
    CHECK(more.top().key == 5 && more.top().id == 6);

    constexpr by<&small::key> less;
    static_assert(less(small{9, 1}, small{1, 2}) && !less(small{1, 2}, small{9, 1}));
    vibes::priority_queue<only_moves, std::vector<only_moves>, by<&only_moves::key>> q;
    for (int i = 0; i < 1000; ++i) q.push({i * 7919 % 1000, std::make_unique<int>(i * 7919 % 1000)});
    auto moved = std::move(q);
    for (int i = 999; i >= 0; --i, moved.pop()) CHECK(moved.top().key == i && *moved.top().value == i);
    using queue = decltype(q);
    auto values = [] {
        std::vector<only_moves> v;
        for (int i : {2, 0, 1}) v.push_back({i, std::make_unique<int>(i)});
        return v;
    };
    auto check = [](queue a, int n) {
        CHECK(a.size() == static_cast<std::size_t>(n));
        for (int i = n - 1; i >= 0; --i, a.pop())
            CHECK(a.top().key == i && a.top().value && *a.top().value == i);
    };
    by<&only_moves::key> order;
    std::allocator<only_moves> alloc;
    check(queue(order, values()), 3);
    check(queue(order, values(), alloc), 3);
    auto extra = only_moves{3, std::make_unique<int>(3)};
    auto first = std::make_move_iterator(&extra);
    check(queue(first, first + 1, order, values()), 4);
    extra.value = std::make_unique<int>(3);
    check(queue(first, first + 1, order, values(), alloc), 4);
    // Elements of the queue itself, also when it has to grow.
    vibes::priority_queue<large, std::vector<large>, by<&large::key>> own;
    own.push(maker<large>::make(0));
    for (int i = 0; i < 300; ++i) own.push(own.top());
    for (; own.size() > 1; own.pop()) { const auto x = own.top(); own.pop(); CHECK(own.top() == x && own.top().id == x.id); if (own.size() == 1) break; }
}

struct hides_address { int key; std::string text; hides_address* operator&() const { return nullptr; } };
struct with_text { char name[8]; int id; };
struct by_letter { bool operator()(const char* a, const char* b) const { return std::string_view(a) < b; } };
struct with_volatile { volatile int key; int id; };
void unusual_parts() {
    vibes::priority_queue<hides_address, std::vector<hides_address>, vibes::by<&hides_address::key>> a;
    for (int i = 0; i < 100; ++i) a.push({i * 37 % 100, "text"});
    for (int i = 99; i >= 0; --i, a.pop()) CHECK(a.top().key == i && a.top().text == "text");
    vibes::priority_queue<with_text, std::vector<with_text>, vibes::by<&with_text::name, by_letter>> b;
    b.push({"b", 1});
    b.push({"c", 2});
    b.push({"a", 3});
    CHECK(b.top().id == 2);
    vibes::priority_queue<with_volatile, std::vector<with_volatile>, vibes::by<&with_volatile::key>> c;
    c.push({1, 2});
    c.push({3, 4});
    CHECK(c.top().id == 4);
    // A projection that throws leaves the queue as it was.
    constexpr auto positive = [](const large& x) { return x.id >= 0 ? x.id : throw x.id; };
    vibes::priority_queue<large, std::vector<large>, vibes::by<positive>> d;
    std::vector<large> in;
    for (int i = 0; i < 200; ++i) {
        in.push_back({std::string(30, 'x'), i, 0});
        d.push(in.back());
#if VIBES_VECTOR_QUEUE // std::priority_queue may keep the new element.
        try { d.push({std::string(30, 'y'), -1, 0}); CHECK(false); } catch (int) {}
#endif
        CHECK(d.size() == in.size() && d.top().id == i);
    }
    in[150].id = -1;
    try { decltype(d) e(in.begin(), in.end()); CHECK(false); } catch (int) {}
}

// ---- Errors ----

#if VIBES_TEST_PART == 5
int until_error = -1; // Counts down with every copy and every block of memory.
int alive = 0;
void may_fail() { if (until_error > 0 && --until_error == 0) throw std::bad_alloc(); }
struct fragile {
    int key, id;
    fragile(int k, int i) : key(k), id(i) { ++alive; }
    fragile(const fragile& o) : key(o.key), id(o.id) { may_fail(); ++alive; }
    fragile& operator=(const fragile&) = default;
    ~fragile() { --alive; }
    bool operator==(const fragile& o) const { return key == o.key; }
};
void failing_construction() {
    constexpr auto positive = [](const fragile& x) { return x.key >= 0 ? x.key : throw x.key; };
    using queue = vibes::priority_queue<fragile, std::vector<fragile>, vibes::by<positive>>;
    const std::forward_list<fragile> in{{2, 0}, {1, 1}, {-1, 2}};
    const int before = alive;
    try { queue q(in.begin(), in.end()); CHECK(false); } catch (int) {}
    CHECK(alive == before);
}
struct text_and_key { int key; std::string text; };
void failing_moves() {
    vibes::priority_queue<text_and_key, std::vector<text_and_key>, vibes::by<&text_and_key::key>> q;
    int failed = 0;
    for (int i = 0; i < 3000; ++i) {
        text_and_key x{i * 7 % 1000, std::string(40, 'x')};
        until_error = 1;
        try { q.push(std::move(x)); } catch (const std::bad_alloc&) { ++failed; CHECK(x.text.size() == 40); until_error = -1; q.push(std::move(x)); }
        until_error = -1;
    }
    CHECK(failed > 0 && q.size() == 3000);
}
// A call that fails leaves the queue as it was.
template<class T, class Compare, class Make>
void failing_calls(Make make) {
    {
        std::priority_queue<T, std::vector<T>, Compare> a;
        vibes::priority_queue<T, std::vector<T>, Compare> b;
        int failed = 0;
        std::uint64_t gone = 0;
        for (int i = 0; i < 60000; ++i) {
            const bool grows = i / 5000 % 2 == 0;
            if (a.empty() || below(100) < (grows ? 60 : 40)) {
                const T x = make();
                until_error = below(3) == 0 ? static_cast<int>(1 + below(20)) : -1;
                bool pushed = false;
                try { b.push(x); pushed = true; } catch (const std::bad_alloc&) { ++failed; }
                until_error = -1;
                if (pushed) a.push(x);
            } else {
                gone += id_of(a.top()) - id_of(b.top());
                a.pop();
                b.pop();
            }
            check_same(a, b);
            if (i % 50 == 0) {
                const std::vector<T> in(20 + below(200), make());
                until_error = static_cast<int>(1 + below(i % 100 == 0 ? 2 * a.size() + 2 : 5));
                try {
                    decltype(b) other(in.begin(), in.end());
                    auto copy = b;
                    other = b;
                    b.swap(other);
                } catch (const std::bad_alloc&) { ++failed; }
                until_error = -1;
                check_drain(a, b, gone);
            }
        }
        CHECK(failed > 100);
        check_drain(a, b, gone);
    }
    CHECK(alive == 0);
}
#endif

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

#if VIBES_TEST_PART == 5
[[gnu::noinline]] void* operator new(std::size_t n) {
    may_fail();
    if (void* const p = std::malloc(n)) return p;
    throw std::bad_alloc();
}
[[gnu::noinline]] void* operator new(std::size_t n, std::align_val_t a) {
    may_fail();
    if (void* const p = std::aligned_alloc(static_cast<std::size_t>(a), (n + static_cast<std::size_t>(a) - 1) & -static_cast<std::size_t>(a))) return p;
    throw std::bad_alloc();
}
[[gnu::noinline]] void operator delete(void* p) noexcept { std::free(p); }
[[gnu::noinline]] void operator delete(void* p, std::size_t) noexcept { std::free(p); }
[[gnu::noinline]] void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
[[gnu::noinline]] void operator delete(void* p, std::size_t, std::align_val_t) noexcept { std::free(p); }
#endif

int main() {
#if VIBES_TEST_PART == 0
    which_are_vectors();
    deduction();
    exact_floats();
    plain_queues();
    own_orders();
    by_a_part();
    unusual_parts();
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
#elif VIBES_TEST_PART == 5
    random_calls<small, vibes::by<&small::key>>(10);
    random_calls<small, vibes::by<&small::key, std::greater<int>>>(6);
    random_calls<middle, vibes::by<&middle::key, std::greater<>>>(10);
    random_calls<large, vibes::by<&large::key>>(10);
    random_calls<whole_number, vibes::by<&whole_number::key>>(10);
    random_calls<whole_number, vibes::by<&whole_number::key, std::greater<>>>(10);
    random_calls<key_in_the_middle, vibes::by<&key_in_the_middle::key>>(6);
    random_calls<large, vibes::by<[](const large& x) { return static_cast<double>(x.key); }, std::ranges::greater>>(6);
#if VIBES_VECTOR_QUEUE // std::priority_queue may lose an element when a copy fails.
    zero_key();
    failing_calls<fragile, vibes::by<&fragile::key>>([] { return fragile(static_cast<int>(below(1000)), static_cast<int>(rng())); });
    failing_construction();
    failing_moves();
    failing_calls<int, std::less<>>([] { return static_cast<int>(rng()); });
    failing_calls<std::pair<double, int>, std::greater<>>([] { return maker<std::pair<double, int>>::make(0); });
#endif
#endif
    std::puts("ok");
}
