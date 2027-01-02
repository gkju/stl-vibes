#include <vibes/sort.hpp>

#include "check.hpp"
#include "../nan.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <functional>
#include <limits>
#include <random>
#include <string>
#include <vector>
#if defined(__unix__)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr bool constant_evaluation() {
    std::array<int, 40> a{};
    for (int i = 0; i < 40; ++i) a[i] = i * 7 % 40;
    vibes::sort(a.begin(), a.end());
    for (int i = 0; i < 40; ++i) if (a[i] != i) return false;
    vibes::sort(a.begin(), a.end(), std::greater<>{});
    return a[0] == 39 && a[39] == 0;
}
static_assert(constant_evaluation());

template<class T>
using raw = std::conditional_t<sizeof(T) == 2, std::uint16_t,
            std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>>;

// Sorted, and the same multiset of bit patterns, so -0.0 and 0.0 both survive.
template<class T, class C>
void check_sorted(const T* before, const T* after, std::size_t n, C comp) {
    CHECK(std::is_sorted(after, after + n, comp));
    std::vector<raw<T>> a(n), b(n);
    if (n) std::memcpy(a.data(), before, n * sizeof(T));
    if (n) std::memcpy(b.data(), after, n * sizeof(T));
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    CHECK(a == b);
}

constexpr int patterns = 19;

template<class T>
void fill(T* a, std::size_t n, int pattern, std::mt19937_64& rng) {
    using lim = std::numeric_limits<T>;
    const auto any = [&] {
        if constexpr (std::is_floating_point_v<T>) return static_cast<T>(std::ldexp(static_cast<double>(static_cast<std::int64_t>(rng())), static_cast<int>(rng() % 80) - 100));
        else return static_cast<T>(rng());
    };
    for (std::size_t i = 0; i < n; ++i) {
        switch (pattern) {
        case 0: a[i] = any(); break;
        case 1: a[i] = static_cast<T>(i); break;
        case 2: a[i] = static_cast<T>(n - i); break;
        case 3: a[i] = T(5); break;
        case 4: a[i] = static_cast<T>(rng() % 2); break;
        case 5: a[i] = static_cast<T>(rng() % 9); break;
        case 6: a[i] = lim::max(); break;
        case 7: a[i] = rng() % 2 ? lim::max() : lim::lowest(); break;
        case 8: a[i] = rng() % 16 ? lim::max() : any(); break;
        case 9: a[i] = rng() % 16 ? lim::lowest() : any(); break;
        case 10: a[i] = static_cast<T>(i < n / 2 ? i : n - i); break;
        case 11: a[i] = static_cast<T>(i % 17); break;
        case 12:
            if constexpr (std::is_floating_point_v<T>) {
                const T special[] = {T(0), -T(0), lim::infinity(), -lim::infinity(), lim::denorm_min(), lim::min(), T(1)};
                a[i] = special[rng() % 7];
            } else a[i] = static_cast<T>(lim::max() - static_cast<T>(rng() % 3));
            break;
        default: a[i] = any();
        }
    }
    if (pattern < 13 || !n) return;
    // In order, except for some. Long ones take out more keys than fit on the stack.
    std::sort(a, a + n);
    const auto disturb = [&](std::size_t count) { while (count--) a[rng() % n] = any(); };
    switch (pattern) {
    case 13: disturb(n / 100 + 1); break;
    case 14: disturb(n / 20 + 1); break;
    case 15: for (std::size_t i = n - n / 20; i < n; ++i) a[i] = any(); break;
    case 16: for (std::size_t i = n - n / 8; i < n; ++i) a[i] = any(); break; // Too many, and that shows late.
    case 17: disturb(n / 100 + 1); std::reverse(a, a + n); break;
    case 18: std::rotate(a + n / 3, a + n / 3 + n / 30, a + n / 2); break;
    }
}

template<class T, class C>
void check_sizes(C comp) {
    std::mt19937_64 rng(1979);
    std::vector<std::size_t> sizes;
    for (std::size_t n = 0; n <= 600; ++n) sizes.push_back(n);
    for (std::size_t n : {1000, 1023, 1024, 1025, 4099, 20011}) sizes.push_back(n);
    for (auto n : sizes) for (int pattern = 0; pattern < patterns; ++pattern) {
        const std::size_t offset = rng() % (64 / sizeof(T));
        // Guard keys on both sides must survive.
        std::vector<T> a(offset + n + 64, T(77));
        fill(a.data() + offset, n, pattern, rng);
        const auto before = a;
        vibes::sort(a.begin() + offset, a.begin() + offset + n, comp);
        check_sorted(before.data() + offset, a.data() + offset, n, comp);
        for (std::size_t i = 0; i < a.size(); ++i) if (i < offset || i >= offset + n) CHECK(a[i] == T(77));
    }
    for (int pattern = 0; pattern < patterns; ++pattern) {
        std::vector<T> a(emulated ? 1 << 16 : 1 << 20);
        fill(a.data(), a.size(), pattern, rng);
        const auto before = a;
        vibes::sort(a.data(), a.data() + a.size(), comp);
        check_sorted(before.data(), a.data(), a.size(), comp);
    }
}

// Every input of zeros and ones for up to 16 keys, and every order of up to 7
// different keys, through the public function and with N known to the compiler.
template<class T, class C>
void check_short(C comp) {
    std::array<T, 24> a;
    const auto check = [&](const std::array<T, 16>& in, std::size_t n) {
        a.fill(T(77));
        std::copy_n(in.begin(), n, a.begin() + 4);
        vibes::sort(a.begin() + 4, a.begin() + 4 + static_cast<std::ptrdiff_t>(n), comp);
        check_sorted(in.data(), a.data() + 4, n, comp);
        for (std::size_t i = 0; i < a.size(); ++i) if (i < 4 || i >= n + 4) CHECK(a[i] == T(77));
        const auto known = [&]<std::size_t N>(std::integral_constant<std::size_t, N>) {
            if (n != N) return;
            auto b = in;
            vibes::sort(b.data(), b.data() + N, comp);
            CHECK(std::equal(b.begin(), b.begin() + N, a.begin() + 4) && std::equal(b.begin() + N, b.end(), in.begin() + N));
        };
        [&]<std::size_t... I>(std::index_sequence<I...>) {
            (known(std::integral_constant<std::size_t, I>{}), ...);
        }(std::make_index_sequence<13>{});
    };
    std::array<T, 16> in{};
    for (std::size_t n = 0; n <= 16; ++n)
        for (std::uint32_t bits = 0; bits < 1u << n; bits += n > 12 ? 7 : 1) {
            for (std::size_t i = 0; i < n; ++i) in[i] = static_cast<T>(bits >> i & 1);
            check(in, n);
        }
    for (std::size_t n = 2; n <= 7; ++n) {
        for (std::size_t i = 0; i < n; ++i) in[i] = static_cast<T>(i + 1);
        do check(in, n); while (std::next_permutation(in.begin(), in.begin() + static_cast<std::ptrdiff_t>(n)));
    }
}

#if VIBES_SORT_AVX512
// The 0-1 principle: a comparator network that sorts every input of zeros and
// ones sorts everything. Check the networks for up to 8 rows completely, and each
// merge with every pair of sorted halves.
template<class T, bool Down>
void check_networks() {
    using O = vibes::detail::sorting::order<T, Down>;
    constexpr auto w = O::lanes;
    const T low = Down ? T(1) : T(0), high = Down ? T(0) : T(1);
    alignas(64) T lanes[16][w];
    const auto network = [&]<std::size_t N>(std::integral_constant<std::size_t, N>) {
        for (std::uint32_t bits = 0; bits < 1u << N; bits += w) {
            __m512i row[N];
            for (std::size_t r = 0; r < N; ++r) {
                for (std::size_t k = 0; k < w; ++k) lanes[r][k] = (bits + k) >> r & 1 ? high : low;
                row[r] = _mm512_load_si512(lanes[r]);
            }
            vibes::detail::sorting::run_network<O>(row);
            for (std::size_t r = 0; r < N; ++r) _mm512_store_si512(lanes[r], row[r]);
            for (std::size_t k = 0; k < w; ++k) {
                const auto ones = static_cast<std::size_t>(std::popcount((bits + k) & ((1u << N) - 1)));
                for (std::size_t r = 0; r < N; ++r) CHECK(lanes[r][k] == (r + ones >= N ? high : low));
            }
        }
    };
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        (network(std::integral_constant<std::size_t, I + 2>{}), ...);
    }(std::make_index_sequence<7>{});
    const auto merges = [&]<std::size_t C>(std::integral_constant<std::size_t, C>) {
        constexpr std::size_t half = 16 * C / 2;
        for (std::size_t p = 0; p <= half; ++p) for (std::size_t q = 0; q <= half; ++q) {
            __m512i row[16];
            for (std::size_t r = 0; r < 16; ++r) {
                for (std::size_t k = 0; k < w; ++k) {
                    const auto c = k % C, at = r * (C / 2) + c % (C / 2);
                    lanes[r][k] = at < (c < C / 2 ? p : q) ? low : high;
                }
                row[r] = _mm512_load_si512(lanes[r]);
            }
            vibes::detail::sorting::merge_rows<O, C>(row);
            for (std::size_t r = 0; r < 16; ++r) {
                row[r] = vibes::detail::sorting::merge_lanes<O, C / 4>(vibes::detail::sorting::exchange_lanes<O, C - 1, C / 2>(row[r]));
                _mm512_store_si512(lanes[r], row[r]);
                for (std::size_t k = 0; k < C; ++k) CHECK(lanes[r][k] == (r * C + k < p + q ? low : high));
            }
        }
    };
    merges(std::integral_constant<std::size_t, 2>{});
    merges(std::integral_constant<std::size_t, 4>{});
    merges(std::integral_constant<std::size_t, 8>{});
    if constexpr (w >= 16) merges(std::integral_constant<std::size_t, 16>{});
}

// Every pivot value and small depth limits, including the heapsort fallback.
template<class T>
void check_parts() {
    using O = vibes::detail::sorting::order<T, false>;
    std::mt19937_64 rng(7);
    alignas(64) T buffer[vibes::detail::sorting::buffer_size<T>];
    for (std::size_t n = vibes::detail::sorting::base_size<T> + 1; n < 1200; n += 1 + rng() % 5) {
        std::vector<T> a(n);
        fill(a.data(), n, static_cast<int>(rng() % patterns), rng);
        const auto before = a;
        const T pivot = a[rng() % n];
        const auto front = vibes::detail::sorting::partition<O>(a.data(), n, pivot, buffer);
        for (std::size_t i = 0; i < n; ++i) CHECK((i < front) == !(pivot < a[i]));
        std::sort(a.begin(), a.end());
        check_sorted(before.data(), a.data(), n, std::less<>{});
        for (int depth = 0; depth < 5; ++depth) {
            a = before;
            vibes::detail::sorting::random_bits random;
            vibes::detail::sorting::quicksort<O>(a.data(), n, depth, buffer, random);
            check_sorted(before.data(), a.data(), n, std::less<>{});
        }
    }
}

template<class T>
void nan_loses_no_keys() {
    using O = vibes::detail::sorting::order<T, false>;
    std::mt19937_64 rng(3);
    const auto all = [&](std::size_t n) {
        check_with_nan<T>(n, rng, [](T* a, T* b) { vibes::sort(a, b); });
        check_with_nan<T>(n, rng, [](T* a, T* b) { vibes::sort(a, b, std::greater<>{}); });
        if (n <= vibes::detail::sorting::base_size<T>) return;
        const auto depth = static_cast<int>(rng() % 5);
        check_with_nan<T>(n, rng, [&](T* a, T* b) {
            alignas(64) T buffer[vibes::detail::sorting::buffer_size<T>];
            vibes::detail::sorting::random_bits random;
            vibes::detail::sorting::quicksort<O>(a, b - a, depth, buffer, random);
        });
    };
    vibes::detail::sorting::repeat<7>([&](auto i) {
        constexpr std::size_t n = decltype(i)::value + 2;
        for (int j = 0; j < 1000; ++j)
            check_with_nan<T>(n, rng, [](T* a, T*) { vibes::detail::sorting::sort_exactly<O, n>(a); });
    });
    for (std::size_t n = 0; n < 1200; ++n) for (int i = 0; i < (n < 260 ? 20 : 2); ++i) all(n);
    for (std::size_t n : {5000, 5001, 100'000}) for (int i = 0; i < 20; ++i) all(n);
}
#endif

#if defined(__unix__)
template<class T>
void guard_pages() {
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto mem = static_cast<char*>(mmap(nullptr, page * 4, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    CHECK(mem != MAP_FAILED);
    CHECK(mprotect(mem, page, PROT_NONE) == 0 && mprotect(mem + 3 * page, page, PROT_NONE) == 0);
    std::mt19937_64 rng(11);
    for (std::size_t n = 0; n <= 2 * page / sizeof(T); n += n < 600 ? 1 : 37) {
        for (T* a : {reinterpret_cast<T*>(mem + page), reinterpret_cast<T*>(mem + 3 * page) - n}) {
            fill(a, n, 0, rng);
            const std::vector<T> before(a, a + n);
            vibes::sort(a, a + n);
            check_sorted(before.data(), a, n, std::less<>{});
        }
    }
    CHECK(munmap(mem, page * 4) == 0);
}

#if VIBES_SORT_AVX512 && defined(CHECK_SPEED)
// A masked store that reaches into a page without a mapping is very slow, even if
// its mask is empty. Equal keys never move, so sorting them next to a page that
// nobody has touched must take about as long as next to one in use. It used to
// take about 40 times as long. The best of several runs keeps out other load.
template<class T>
void no_stores_past_the_end() {
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    const std::size_t bytes = 64 * page, n = bytes / sizeof(T);
    auto mem = static_cast<char*>(mmap(nullptr, bytes + page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    CHECK(mem != MAP_FAILED);
    const auto keys = reinterpret_cast<T*>(mem);
    const auto best = [&] {
        auto least = std::chrono::steady_clock::duration::max();
        for (int i = 0; i < 20; ++i) {
            std::fill(keys, keys + n, T(7));
            const auto start = std::chrono::steady_clock::now();
            vibes::sort(keys, keys + n);
            least = std::min(least, std::chrono::steady_clock::now() - start);
        }
        return least;
    };
    const auto untouched = best();
    mem[bytes] = 1;
    CHECK(untouched < 8 * best());
    CHECK(munmap(mem, bytes + page) == 0);
}
#endif
#endif

template<class T>
void type_cases() {
    check_short<T>(std::less<>{});
    check_short<T>(std::greater<>{});
    check_sizes<T>(std::less<>{});
    check_sizes<T>(std::greater<T>{});
#if VIBES_SORT_AVX512
    if constexpr (vibes::detail::sorting::can_compress<T>) {
        check_networks<T, false>();
        check_networks<T, true>();
        check_parts<T>();
    }
#endif
#if defined(__unix__)
    guard_pages<T>();
#if VIBES_SORT_AVX512 && defined(CHECK_SPEED)
    no_stores_past_the_end<T>();
#endif
#endif
}

void fallback_cases() {
    std::deque<int> d{3, 1, 2};
    vibes::sort(d.begin(), d.end());
    CHECK((d == std::deque<int>{1, 2, 3}));
    std::vector<std::string> s{"c", "a", "b"};
    vibes::sort(s.begin(), s.end(), std::greater<>{});
    CHECK(s.front() == "c" && s.back() == "a");
    std::vector<unsigned char> bytes{200, 3, 100};
    vibes::sort(bytes.begin(), bytes.end());
    CHECK(bytes.front() == 3 && bytes.back() == 200);
    std::vector<bool> flags{true, false, true};
    vibes::sort(flags.begin(), flags.end());
    CHECK(!flags[0] && flags[1]);
    std::vector<int> a(1000);
    for (int i = 0; i < 1000; ++i) a[i] = i;
    vibes::sort(a.begin(), a.end(), [](int x, int y) { return x % 10 != y % 10 ? x % 10 < y % 10 : x < y; });
    CHECK(a[0] == 0 && a[1] == 10 && a[999] == 999);
}

} // namespace

int main() {
    type_cases<std::int16_t>();
    type_cases<std::uint16_t>();
    type_cases<std::int32_t>();
    type_cases<std::uint32_t>();
    type_cases<std::int64_t>();
    type_cases<std::uint64_t>();
    type_cases<float>();
    type_cases<double>();
#if VIBES_SORT_AVX512
    nan_loses_no_keys<float>();
    nan_loses_no_keys<double>();
#endif
    fallback_cases();
}
