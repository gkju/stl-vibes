// Compares the shim's overloads with the standard templates, which stay reachable
// through explicit template arguments. Compiled once per language version.
#include <algorithm>
#include <numeric>

#include <array>
#include <complex>
#include <cstdint>
#include <cstring>
#include <deque>
#include <forward_list>
#include <functional>
#include <limits>
#include <list>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>
#if __cplusplus >= 202002L
#include <span>
#endif
#include <sys/mman.h>
#include <unistd.h>

#include "../../tests/sequence/check.hpp"
#include "../src/kernels.hpp"

#if !VIBES_SHIM_ACTIVE
#error "The shim is not in front of the standard headers"
#endif

// Replaces src/mode.cpp, to see which calls reach a kernel.
namespace vibes_shim {
int mode = 0;
static int calls = 0;
void add_call(call, std::size_t) { ++calls; }
}

namespace {

// Whether 'f' reached a kernel.
template<class F>
bool reaches(F f) {
    const int before = vibes_shim::calls;
    f();
    return vibes_shim::calls != before;
}

template<class T> using uniform = std::uniform_int_distribution<T>;

template<class T>
T any(std::mt19937_64& rng) {
    return static_cast<T>(rng());
}
template<> float any<float>(std::mt19937_64& rng) { return static_cast<float>(static_cast<std::int64_t>(rng())); }
template<> double any<double>(std::mt19937_64& rng) { return static_cast<double>(static_cast<std::int64_t>(rng())); }

template<class T>
std::vector<T> input(std::size_t n, int pattern, std::mt19937_64& rng) {
    std::vector<T> v(n);
    for (std::size_t i = 0; i < n; ++i) {
        switch (pattern) {
        case 0: v[i] = any<T>(rng); break;
        case 1: v[i] = static_cast<T>(rng() % 3); break;
        case 2: v[i] = static_cast<T>(i); break;
        case 3: v[i] = static_cast<T>(n - i); break;
        case 4: v[i] = T(7); break;
        default: v[i] = static_cast<T>(i / 5 % 50); break;
        }
    }
    return v;
}

template<class T> using iter = typename std::vector<T>::iterator;
template<class T> using citer = typename std::vector<T>::const_iterator;

template<class T>
void test_sort(const std::vector<T>& v, bool reached) {
    using R = std::reverse_iterator<iter<T>>;
    using P = std::reverse_iterator<T*>;
    auto up = v, down = v;
    std::sort<iter<T>>(up.begin(), up.end());
    std::sort<iter<T>, std::greater<T>>(down.begin(), down.end(), std::greater<T>());
#define SORTED(expected, ...) do { \
        auto a = v; \
        CHECK(reaches([&] { __VA_ARGS__; }) == reached); \
        CHECK(a == expected); \
    } while (false)
    SORTED(up, std::sort(a.begin(), a.end()));
    SORTED(up, std::sort(a.data(), a.data() + a.size()));
    SORTED(up, std::sort(a.begin(), a.end(), std::less<T>()));
    SORTED(down, std::sort(a.begin(), a.end(), std::greater<T>()));
    SORTED(down, std::sort(a.data(), a.data() + a.size(), std::greater<T>()));
    SORTED(down, std::sort(a.rbegin(), a.rend()));
    SORTED(down, std::sort(P(a.data() + a.size()), P(a.data())));
    SORTED(down, sort(R(a.end()), R(a.begin()))); // found through the iterator's namespace
#if __cplusplus >= 201402L
    SORTED(up, std::sort(a.begin(), a.end(), std::less<>()));
    SORTED(down, std::sort(a.begin(), a.end(), std::greater<>()));
#endif
    if (std::is_integral<T>::value) {
        SORTED(up, std::stable_sort(a.begin(), a.end()));
        SORTED(down, std::stable_sort(a.data(), a.data() + a.size(), std::greater<T>()));
    }
    // Not an order the shim knows.
    auto a = v;
    CHECK(!reaches([&] { std::sort(a.begin(), a.end(), [](T x, T y) { return x < y; }); }));
    CHECK(a == up);
#undef SORTED
}

template<class T, class U>
void test_value(const std::vector<T>& v, U value) {
    using I = iter<T>;
    using C = citer<T>;
    auto a = v, b = v;
    CHECK(std::find(v.begin(), v.end(), value) == (std::find<C, U>(v.begin(), v.end(), value)));
    CHECK(std::find(v.data(), v.data() + v.size(), value) - v.data() ==
          (std::find<C, U>(v.begin(), v.end(), value) - v.begin()));
    CHECK(std::count(v.begin(), v.end(), value) == (std::count<C, U>(v.begin(), v.end(), value)));

    // The elements after the new end must match too.
    const auto i = std::remove(a.begin(), a.end(), value) - a.begin();
    const auto j = std::remove<I, U>(b.begin(), b.end(), value) - b.begin();
    CHECK(i == j && a == b);

    std::vector<T> c(v.size(), T(1)), d = c;
    const auto k = std::remove_copy(v.begin(), v.end(), c.data(), value) - c.data();
    const auto l = std::remove_copy<C, I, U>(v.begin(), v.end(), d.begin(), value) - d.begin();
    CHECK(k == l && c == d);

    a = v, b = v;
    std::replace(a.begin(), a.end(), value, U(3));
    std::replace<I, U>(b.begin(), b.end(), value, U(3));
    CHECK(a == b);
}

template<class T, class U>
void test_sum(const std::vector<T>& v, U init) {
    using C = citer<T>;
    CHECK(std::accumulate(v.begin(), v.end(), init) == (std::accumulate<C, U>(v.begin(), v.end(), init)));
    CHECK(std::accumulate(v.data(), v.data() + v.size(), init, std::plus<U>()) ==
          (std::accumulate<C, U>(v.begin(), v.end(), init)));
}

template<class T>
void test_integers(const std::vector<T>& v, std::mt19937_64& rng, bool small) {
    using I = iter<T>;
    using C = citer<T>;
    const T value = v.empty() ? T(1) : v[rng() % v.size()];
    test_value(v, value);
    test_value(v, T(99));
    test_value(v, static_cast<int>(value));
    test_value(v, -1);
    test_value(v, 300);
    test_value(v, 100000L);
    test_value(v, ~0u);
    test_value(v, ~0ull - 5);
    test_value(v, true);
    test_value(v, 'a');

    CHECK(std::adjacent_find(v.begin(), v.end()) == std::adjacent_find<C>(v.begin(), v.end()));
    CHECK(std::min_element(v.begin(), v.end()) == std::min_element<C>(v.begin(), v.end()));
    CHECK(std::max_element(v.begin(), v.end()) == std::max_element<C>(v.begin(), v.end()));
    CHECK(std::minmax_element(v.begin(), v.end()) == std::minmax_element<C>(v.begin(), v.end()));

    auto w = v;
    if (!w.empty() && rng() % 4) w[rng() % w.size()] ^= T(1);
    CHECK(std::mismatch(v.begin(), v.end(), w.begin()) == (std::mismatch<C, I>(v.begin(), v.end(), w.begin())));
    CHECK(std::mismatch(v.begin(), v.end(), w.data()).second - w.data() ==
          std::mismatch(v.data(), v.data() + v.size(), w.begin()).second - w.begin());
#if __cplusplus >= 201402L
    const auto cut = w.begin() + static_cast<std::ptrdiff_t>(w.size() / 4 * 3);
    CHECK(std::mismatch(v.begin(), v.end(), w.begin(), cut) ==
          (std::mismatch<C, I>(v.begin(), v.end(), w.begin(), cut)));
    CHECK(std::mismatch(w.begin(), cut, v.begin(), v.end()) ==
          (std::mismatch<I, C>(w.begin(), cut, v.begin(), v.end())));
#endif

    auto a = v, b = v;
    const auto i = std::unique(a.begin(), a.end()) - a.begin();
    const auto j = std::unique<I>(b.begin(), b.end()) - b.begin();
    CHECK(i == j && a == b);
    std::vector<T> c(v.size(), T(1)), d = c;
    const auto k = std::unique_copy(v.data(), v.data() + v.size(), c.begin()) - c.begin();
    const auto l = std::unique_copy<C, I>(v.begin(), v.end(), d.begin()) - d.begin();
    CHECK(k == l && c == d);

    // Overflow is undefined for signed sums, here and in the standard loop.
    test_sum(v, 5u);
    test_sum(v, ~0ull);
    if (small) {
        test_sum(v, 0);
        test_sum(v, -9LL);
        test_sum(v, static_cast<short>(4));
        test_sum(v, static_cast<unsigned char>(200));
        test_sum(v, 0.5);
    }
    // The value is an element of the range.
    if (!v.empty()) {
        const auto at = rng() % v.size(), to = rng() % v.size();
        a = v, b = v;
        const auto m = std::remove(a.begin(), a.end(), a[at]) - a.begin();
        const auto o = std::remove<I, T>(b.begin(), b.end(), b[at]) - b.begin();
        CHECK(m == o && a == b);
        a = v, b = v;
        std::replace(a.begin(), a.end(), a[at], a[to]);
        std::replace<I, T>(b.begin(), b.end(), b[at], b[to]);
        CHECK(a == b);
    }
}

const std::size_t sizes[] = {0, 1, 2, 15, 16, 17, 31, 63, 64, 65, 66, 79, 80, 95, 96, 97, 127, 128, 129,
                             200, 255, 256, 257, 1000, 4096, 9001, 40000};

template<class T, bool Sort>
struct run_sort { static void run(const std::vector<T>& v) { test_sort(v, v.size() >= 96); } };
template<class T>
struct run_sort<T, false> { static void run(const std::vector<T>&) {} };

template<class T>
void test_integer_type(std::mt19937_64& rng) {
    for (const auto n : sizes) {
        for (int pattern = 0; pattern < 6; ++pattern) {
            const auto v = input<T>(n, pattern, rng);
            test_integers(v, rng, pattern != 0 && n <= 4096);
            run_sort<T, sizeof(T) != 1>::run(v);
        }
    }
    const auto v = input<T>(1000, 1, rng);
    auto w = v;
    CHECK(reaches([&] { (void)std::count(v.begin(), v.end(), T(1)); }));
    CHECK(reaches([&] { (void)std::count(v.begin(), v.end(), 1); }));
    CHECK(reaches([&] { (void)std::find(v.begin(), v.end(), T(9)); }) == (sizeof(T) != 1));
    CHECK(reaches([&] { (void)std::min_element(v.begin(), v.end()); }));
    CHECK(reaches([&] { (void)std::max_element(v.data(), v.data() + v.size()); }));
    CHECK(reaches([&] { (void)std::minmax_element(v.begin(), v.end()); }));
    CHECK(reaches([&] { (void)std::mismatch(v.begin(), v.end(), w.begin()); }));
    CHECK(reaches([&] { (void)std::accumulate(v.begin(), v.end(), 0); }));
    CHECK(reaches([&] { std::replace(w.begin(), w.end(), T(1), T(2)); }));
    CHECK(reaches([&] { (void)std::remove(w.begin(), w.end(), T(2)); }));
    CHECK(reaches([&] { (void)std::unique(w.begin(), w.end()); }));
    CHECK(reaches([&] { std::unique_copy(v.begin(), v.end(), w.begin()); }));
    CHECK(reaches([&] { std::remove_copy(v.begin(), v.end(), w.begin(), T(1)); }));
    std::iota(w.begin(), w.end(), T(0));
    CHECK(reaches([&] { (void)std::adjacent_find(w.begin(), w.end()); }));
    vibes_shim::mode = 0;
    CHECK(!reaches([&] { (void)std::count(v.begin(), v.end(), T(1)); }));
    vibes_shim::mode = 2;
}

template<class T>
void test_float_type(std::mt19937_64& rng) {
    for (const auto n : sizes)
        for (int pattern = 0; pattern < 6; ++pattern)
            test_sort(input<T>(n, pattern, rng), n >= 96);

    // NaN stays with std::sort, bit for bit.
    auto a = input<T>(1000, 0, rng);
    a[500] = std::numeric_limits<T>::quiet_NaN();
    auto b = a;
    CHECK(!reaches([&] { std::sort(a.begin(), a.end()); }));
    std::sort<iter<T>>(b.begin(), b.end());
    CHECK(!std::memcmp(a.data(), b.data(), a.size() * sizeof(T)));

    // stable_sort may not reorder zeros of different sign.
    for (std::size_t i = 0; i < a.size(); ++i) a[i] = i % 3 ? T(0) : -T(0);
    b = a;
    CHECK(!reaches([&] { std::stable_sort(a.begin(), a.end()); }));
    CHECK(!std::memcmp(a.data(), b.data(), a.size() * sizeof(T)));
}

// Calls that must keep compiling and must not reach a kernel.
struct point {
    int x, y;
    bool operator==(const point& o) const { return x == o.x && y == o.y; }
    bool operator<(const point& o) const { return x < o.x; }
};
enum kind { red, green };

bool descending(int a, int b) { return a > b; }

struct own_iterator : std::vector<int>::iterator {
    using base = std::vector<int>::iterator;
    explicit own_iterator(base i) : base(i) {}
};

void test_other_calls() {
    const std::size_t n = 500;
    std::vector<int> v(n);
    for (std::size_t i = 0; i < n; ++i) v[i] = static_cast<int>(i * 37 % 101);
    CHECK(!reaches([&] {
        std::sort(v.begin(), v.end(), descending);
        std::sort(v.begin(), v.end(), &descending);
        std::sort(v.begin(), v.end(), std::function<bool(int, int)>(descending));
        std::sort(v.begin(), v.end(), std::greater<long>());
        (void)std::min_element(v.begin(), v.end(), std::greater<int>());
        (void)std::max_element(v.begin(), v.end(), descending);
        (void)std::minmax_element(v.begin(), v.end(), descending);
        (void)std::find_if(v.begin(), v.end(), [](int x) { return x == 3; });
        (void)std::count_if(v.begin(), v.end(), [](int x) { return x == 3; });
        (void)std::find(v.begin(), v.end(), 2.5);
        (void)std::count(v.begin(), v.end(), 3.0f);
        (void)std::accumulate(v.begin(), v.end(), 0.0);
        (void)std::accumulate(v.begin(), v.end(), 1, std::multiplies<int>());
        (void)std::accumulate(v.begin(), v.end(), 0, [](int a, int b) { return a + b; });
        (void)std::accumulate(v.begin(), v.end(), 0L, std::plus<int>());
        (void)std::accumulate(v.begin(), v.end(), std::string(), [](std::string s, int) { return s; });
        (void)std::adjacent_find(v.begin(), v.end(), descending);
        (void)std::unique(v.begin(), v.end(), descending);
        (void)std::mismatch(v.begin(), v.end(), v.begin(), descending);
#if __cplusplus >= 201402L
        (void)std::mismatch(v.begin(), v.end(), v.begin(), v.end(), descending);
#endif

        std::deque<int> d(v.begin(), v.end());
        std::sort(d.begin(), d.end());
        (void)std::unique(d.begin(), d.end());
        (void)std::accumulate(d.begin(), d.end(), 0);
        std::list<int> l(v.begin(), v.end());
        (void)std::find(l.begin(), l.end(), 7);
        (void)std::min_element(l.begin(), l.end());
        (void)std::mismatch(l.begin(), l.end(), v.begin());
        (void)std::mismatch(v.begin(), v.end(), l.begin());
        std::forward_list<int> f(v.begin(), v.end());
        (void)std::adjacent_find(f.begin(), f.end());
        std::set<int> s(v.begin(), v.end());
        (void)std::count(s.begin(), s.end(), 7);
        std::vector<int> out;
        std::unique_copy(v.begin(), v.end(), std::back_inserter(out));
        std::remove_copy(v.begin(), v.end(), std::back_inserter(out), 5);
        std::vector<long> wide(v.size());
        std::unique_copy(v.begin(), v.end(), wide.begin());
        (void)std::mismatch(v.begin(), v.end(), wide.begin());

        std::vector<bool> flags(n, true);
        (void)std::count(flags.begin(), flags.end(), true);
        (void)std::find(flags.begin(), flags.end(), false);
        (void)std::accumulate(flags.begin(), flags.end(), 0);
        std::sort(flags.begin(), flags.end());
        bool raw_flags[n] = {};
        (void)std::count(raw_flags, raw_flags + n, true);
        std::sort(raw_flags, raw_flags + n);

        std::vector<point> points(n, point{1, 2});
        std::sort(points.begin(), points.end());
        (void)std::find(points.begin(), points.end(), point{1, 3});
        (void)std::unique(points.begin(), points.end());
        (void)std::min_element(points.data(), points.data() + n);
        std::vector<std::string> words(n, "a");
        std::sort(words.begin(), words.end(), std::greater<std::string>());
        (void)std::find(words.begin(), words.end(), "b");
        (void)std::accumulate(words.begin(), words.end(), std::string());
        std::vector<int*> pointers(n, nullptr);
        std::sort(pointers.begin(), pointers.end());
        (void)std::find(pointers.begin(), pointers.end(), nullptr);
        std::vector<kind> kinds(n, red);
        std::sort(kinds.begin(), kinds.end());
        (void)std::count(kinds.begin(), kinds.end(), green);
        std::vector<std::complex<double>> z(n);
        (void)std::accumulate(z.begin(), z.end(), std::complex<double>());
        std::vector<long double> big(n, 1.0L);
        std::sort(big.begin(), big.end());
        std::vector<signed char> tiny(n, 1);
        std::sort(tiny.begin(), tiny.end());
        std::vector<double> reals(n, 1.0);
        (void)std::accumulate(reals.begin(), reals.end(), 0.0);
        (void)std::min_element(reals.begin(), reals.end());
        volatile int watched[n] = {};
        (void)std::count(watched, watched + n, 0);

        own_iterator b(v.begin()), e(v.end());
        own_iterator hit = std::find(b, e, 7);
        (void)hit;

        // Naming a specialisation or taking its address.
        using I = std::vector<int>::iterator;
        void (*by_type)(I, I) = std::sort;
        void (*by_name)(I, I) = std::sort<I>;
        int* (*pointer_min)(int*, int*) = std::min_element<int*>;
        by_name(v.begin(), v.end());
        (void)pointer_min(v.data(), v.data() + n);
        (void)by_type;
        std::thread(std::sort<I>, v.begin(), v.end()).join();
        std::bind(std::sort<I>, v.begin(), v.end())();
    }));
#if __cplusplus >= 202002L
    CHECK(!reaches([&] { std::ranges::sort(v); (void)std::ranges::count(v, 3); }));
    CHECK(reaches([&] { std::span<int> s(v); (void)std::count(s.begin(), s.end(), 3); }));
#endif
    std::array<int, 300> a{};
    CHECK(reaches([&] { std::sort(a.begin(), a.end()); }));
    CHECK(reaches([&] { (void)std::count(a.cbegin(), a.cend(), 0); }));
    std::string s(500, 'x');
    CHECK(reaches([&] { CHECK(std::count(s.begin(), s.end(), 'x') == 500); }));
    int plain[200] = {};
    CHECK(reaches([&] { std::sort(plain, plain + 200); }));
    CHECK(reaches([&] { std::sort(std::begin(plain), std::end(plain), std::greater<int>()); }));
}

// Constant evaluation, with ranges long enough for a kernel at run time.
#if __cplusplus >= 201402L
struct numbers { int a[200]; };
constexpr numbers make_numbers() {
    numbers r{};
    for (int i = 0; i < 200; ++i) r.a[i] = i * 7 % 200;
    return r;
}
constexpr numbers constants = make_numbers();
static_assert(*std::max_element(constants.a, constants.a + 200) == 199, "");
static_assert(*std::minmax_element(constants.a, constants.a + 200).first == 0, "");
#endif
#if __cplusplus >= 202002L
constexpr bool constant_evaluation() {
    auto c = constants;
    std::sort(c.a, c.a + 200, std::greater<>());
    if (c.a[0] != 199 || std::count(c.a, c.a + 200, 5) != 1) return false;
    if (std::find(c.a, c.a + 200, 9) != c.a + 190) return false;
    std::sort(c.a, c.a + 200);
    std::replace(c.a, c.a + 200, 3, 2);
    if (std::adjacent_find(c.a, c.a + 200) != c.a + 2) return false;
    if (std::unique(c.a, c.a + 200) != c.a + 199) return false;
    if (std::remove(c.a, c.a + 199, 0) != c.a + 198) return false;
    int d[200] = {};
    std::unique_copy(c.a, c.a + 198, d);
    std::remove_copy(c.a, c.a + 198, d, 1);
    return std::mismatch(d, d + 100, c.a).first == d && std::accumulate(d, d + 3, 0) == 2 + 4 + 5;
}
static_assert(constant_evaluation());
#endif

// Ranges that end at an unmapped page.
void test_page_edge() {
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto* base = static_cast<char*>(mmap(nullptr, 3 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    CHECK(base != MAP_FAILED);
    CHECK(!mprotect(base, page, PROT_NONE) && !mprotect(base + 2 * page, page, PROT_NONE));
    short* const end = reinterpret_cast<short*>(base + 2 * page);
    for (std::size_t n = 64; n <= page / sizeof(short); n += 61) {
        short* const p = end - n;
        for (std::size_t i = 0; i < n; ++i) p[i] = static_cast<short>(i % 7);
        CHECK(std::find(p, end, 9) == end);
        CHECK(std::adjacent_find(p, end) == end);
        CHECK(std::mismatch(p, end, p).first == end);
        CHECK(std::count(p, end, 0) == static_cast<std::ptrdiff_t>((n + 6) / 7));
        CHECK(*std::max_element(p, end) == 6);
        (void)std::accumulate(p, end, 0);
        std::replace(p, end, 6, 5);
        std::sort(p, end);
        CHECK(std::unique(p, end) == p + 6);
        CHECK(std::remove(p, end, 4) < end);
    }
    munmap(base, 3 * page);
}

} // namespace

int main() {
    __builtin_cpu_init();
    if (!__builtin_cpu_supports("avx512vbmi2")) return 77;
    vibes_shim::mode = 2;
    std::mt19937_64 rng(1);
    test_integer_type<char>(rng);
    test_integer_type<signed char>(rng);
    test_integer_type<unsigned char>(rng);
    test_integer_type<short>(rng);
    test_integer_type<unsigned short>(rng);
    test_integer_type<int>(rng);
    test_integer_type<unsigned>(rng);
    test_integer_type<long>(rng);
    test_integer_type<unsigned long>(rng);
    test_integer_type<long long>(rng);
    test_integer_type<unsigned long long>(rng);
    test_float_type<float>(rng);
    test_float_type<double>(rng);
    test_other_calls();
    test_page_edge();
}
