#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>
#include <vibes/vector.hpp>

#include "check.hpp"

#include <array>
#include <cstdint>
#include <deque>
#include <forward_list>
#include <limits>
#include <numeric>
#include <random>
#include <span>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>
#if defined(__unix__)
#include <sys/mman.h>
#include <unistd.h>
#endif

namespace {

constexpr bool constant_evaluation() {
    std::array<int, 129> a{};
    vibes::iota(a.begin(), a.end(), 1);
    vibes::replace(a.begin(), a.end(), 1, 0);
    return vibes::count(a.begin(), a.end(), 0) == 1 &&
           vibes::find(a.begin(), a.end(), 129) == a.end() - 1 &&
           vibes::minmax_element(a.begin(), a.end()) == std::pair{a.begin(), a.end() - 1} &&
           vibes::accumulate(a.begin(), a.end(), 0) == 129 * 130 / 2 - 1;
}
static_assert(constant_evaluation());

template<class T>
void check_range(T* a, T* b, std::size_t n) {
    auto z = a + n;
    const auto key = n ? a[n / 3] : T{};
    const auto pred = vibes::less_than{key};
    CHECK(vibes::find(a, z, key) == std::find(a, z, key));
    CHECK(vibes::count(a, z, key) == std::count(a, z, key));
    // Random full-width values, every starting offset and guarded end.
    using U = std::make_unsigned_t<T>;
    const U init = std::numeric_limits<U>::max() - 3;
    CHECK(vibes::accumulate(a, z, init) == std::accumulate(a, z, init));
    CHECK(vibes::accumulate(a, z, std::uint64_t{37}) == std::accumulate(a, z, std::uint64_t{37}));
    CHECK(vibes::find_if(a, z, pred) == std::find_if(a, z, pred));
    CHECK(vibes::find_if_not(a, z, pred) == std::find_if_not(a, z, pred));
    CHECK(vibes::count_if(a, z, pred) == std::count_if(a, z, pred));
    CHECK(vibes::all_of(a, z, pred) == std::all_of(a, z, pred));
    CHECK(vibes::any_of(a, z, pred) == std::any_of(a, z, pred));
    CHECK(vibes::none_of(a, z, pred) == std::none_of(a, z, pred));
    CHECK(vibes::adjacent_find(a, z) == std::adjacent_find(a, z));
    CHECK(vibes::min_element(a, z) == std::min_element(a, z));
    CHECK(vibes::max_element(a, z) == std::max_element(a, z));
    CHECK(vibes::minmax_element(a, z) == std::minmax_element(a, z));
    CHECK(vibes::minmax_element(a, z, std::greater<>{}) ==
          std::minmax_element(a, z, std::greater<>{}));

    std::copy(a, z, b);
    CHECK(vibes::equal(a, z, b));
    CHECK(vibes::mismatch(a, z, b) == std::pair{z, b + n});
    if (n) {
        CHECK(!vibes::equal(a, z, b, b + n - 1));
        CHECK(vibes::mismatch(a, z, b, b + n - 1) == std::pair{z - 1, b + n - 1});
        b[n - 1] ^= 1;
        CHECK(!vibes::equal(a, z, b));
        CHECK(vibes::mismatch(a, z, b) == std::pair{z - 1, b + n - 1});
    }

    // Compare the entire destination, including the region past the returned iterator.
    std::fill_n(b, n, T{42});
    std::vector<T> reference(n, T{42});
    auto end = vibes::copy_if(a, z, b, pred);
    auto expected = std::copy_if(a, z, reference.begin(), pred);
    CHECK(end - b == expected - reference.begin());
    CHECK(std::equal(reference.begin(), reference.end(), b));
    end = vibes::unique_copy(a, z, b);
    expected = std::unique_copy(a, z, reference.begin());
    CHECK(end - b == expected - reference.begin());
    CHECK(std::equal(reference.begin(), reference.end(), b));
    end = vibes::remove_copy(a, z, b, key);
    expected = std::remove_copy(a, z, reference.begin(), key);
    CHECK(end - b == expected - reference.begin());
    CHECK(std::equal(reference.begin(), reference.end(), b));
    end = vibes::remove_copy_if(a, z, b, pred);
    expected = std::remove_copy_if(a, z, reference.begin(), pred);
    CHECK(end - b == expected - reference.begin());
    CHECK(std::equal(reference.begin(), reference.end(), b));

    std::copy(a, z, b);
    reference.assign(a, z);
    vibes::replace(b, b + n, key, T{13});
    std::replace(reference.begin(), reference.end(), key, T{13});
    vibes::replace_if(b, b + n, pred, T{11});
    std::replace_if(reference.begin(), reference.end(), pred, T{11});
    CHECK(std::equal(reference.begin(), reference.end(), b));
    std::copy(a, z, b);
    reference.assign(a, z);
    end = vibes::remove(b, b + n, key);
    expected = std::remove(reference.begin(), reference.end(), key);
    CHECK(std::equal(b, end, reference.begin(), expected));
    std::copy(a, z, b);
    reference.assign(a, z);
    end = vibes::unique(b, b + n);
    expected = std::unique(reference.begin(), reference.end());
    CHECK(std::equal(b, end, reference.begin(), expected));
    std::copy(a, z, b);
    reference.assign(a, z);
    end = vibes::remove_if(b, b + n, pred);
    expected = std::remove_if(reference.begin(), reference.end(), pred);
    CHECK(std::equal(b, end, reference.begin(), expected));
}

template<class T>
void integer_sums() {
    constexpr auto w = 64 / sizeof(T);
    std::vector<T> input(17 * w + 1);
    for (std::size_t i = 0; i < input.size(); ++i)
        input[i] = static_cast<T>(static_cast<int>(i % 19) - 9);
    const auto first = input.cbegin();
    for (std::size_t n = 0; n <= input.size(); ++n) {
        const auto last = first + n;
        const auto init = static_cast<T>(-11);
        const auto expected = std::accumulate(first, last, init);
        CHECK(vibes::accumulate(first, last, init) == expected);
        CHECK(vibes::accumulate(first, last, init, std::plus<T>{}) == expected);
        if constexpr (sizeof(T) <= 4) {
            CHECK(vibes::accumulate(first, last, 17u) == std::accumulate(first, last, 17u));
            CHECK(vibes::accumulate(first, last, -31LL) == std::accumulate(first, last, -31LL));
        }
    }

    if constexpr (std::is_signed_v<T>) {
        // Every sequential prefix fits, but summing alternate lanes overflows T.
        const T peak = std::numeric_limits<T>::max();
        for (std::size_t i = 0; i < input.size(); ++i) input[i] = i % 2 ? -peak : peak;
        CHECK(vibes::accumulate(first, input.cend(), T{0}) == peak);
    } else {
        std::fill(input.begin(), input.end(), std::numeric_limits<T>::max());
        CHECK(vibes::accumulate(first, input.cend(), T{2}) == static_cast<T>(2 - input.size()));
        CHECK(vibes::accumulate(first, input.cend(), 1ULL) == std::accumulate(first, input.cend(), 1ULL));
    }
}

template<class T>
void integer_cases() {
    integer_sums<T>();
    constexpr std::size_t w = 64 / sizeof(T);
    std::mt19937 rng(401);
    vibes::vector<T> a(6 * w + 9), b(a.size());
    for (std::size_t offset = 0; offset < w; ++offset) {
        for (auto& x : a) x = static_cast<T>(rng());
        for (std::size_t n : {std::size_t{0}, std::size_t{1}, w - 1, w, w + 1,
                              2 * w - 1, 2 * w, 2 * w + 1, 5 * w + 7}) {
            check_range(a.data() + offset, b.data() + w - offset, n);
        }
    }
    const auto n = 4 * w + 5;
    std::fill_n(a.begin(), n, T{0});
    check_range(a.begin(), b.begin(), n);
    CHECK(vibes::count(a.begin(), a.begin() + n, T{0}) == static_cast<std::ptrdiff_t>(n));
    for (std::size_t i = 0; i < n; ++i) {
        a[i] = std::numeric_limits<T>::max();
        CHECK(vibes::find(a.begin(), a.begin() + n, a[i]) == a.begin() + i);
        CHECK(vibes::find_if_not(a.begin(), a.begin() + n, vibes::equal_to{T{0}}) == a.begin() + i);
        a[i] = 0;
    }
    std::iota(a.begin(), a.begin() + n, T{0});
    a[w] = a[w - 1];
    CHECK(vibes::adjacent_find(a.begin(), a.begin() + n) == a.begin() + w - 1);
    check_range(a.begin(), b.begin(), n);
    for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<T>(i / (w + 1));
    check_range(a.begin(), b.begin(), n);
    a[0] = a[w] = std::numeric_limits<T>::lowest();
    a[1] = a[n - 1] = std::numeric_limits<T>::max();
    check_range(a.begin(), b.begin(), n);
    std::vector<T> big(100003, T{1});
    CHECK(vibes::count(big.cbegin(), big.cend(), T{1}) == 100003);
    CHECK(vibes::find(big.cbegin(), big.cend(), T{}) == big.cend());
}

// Ranges longer than one block of the extrema kernel. Plant the extreme value on
// both sides of block edges, then repeat it later so that only the first tie is right.
// Blocks start at the first cache line, so check edges counted from there as well.
template<class T>
void long_extrema() {
    constexpr std::size_t block = 8192 / sizeof(T), w = 64 / sizeof(T);
    constexpr T low = std::numeric_limits<T>::min(), high = std::numeric_limits<T>::max();
    std::vector<T> storage(5 * block + w - 1);
    const auto same = [](const T* a, const T* z) {
        CHECK(vibes::min_element(a, z) == std::min_element(a, z));
        CHECK(vibes::max_element(a, z) == std::max_element(a, z));
    };
    std::minstd_rand rng(1979);
    for (std::size_t offset : {std::size_t{0}, std::size_t{1}, w / 2, w - 1}) {
        T* const a = storage.data() + offset;
        const std::size_t lead = (-reinterpret_cast<std::uintptr_t>(a) & 63) / sizeof(T);
        for (std::size_t n : {block - 1, block, 2 * block - 1, 2 * block, 2 * block + 1, 2 * block + lead + 1,
                              3 * block - w - 1, 3 * block, 4 * block + w / 2 + 1, 5 * block}) {
            for (int span : {1, 5, 100}) {
                for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<T>(10 + rng() % span);
                same(a, a + n);
                for (T extreme : {low, high}) {
                    for (std::size_t k = 0; k <= 2 * (n / block) + 1; ++k) {
                        const std::size_t edge = k / 2 * block + k % 2 * lead;
                        for (std::size_t at : {edge - w, edge - 1, edge, edge + 1, edge + w - 1, edge + w, n - 1}) {
                            if (at >= n) continue;
                            const T kept = a[at], later = a[n - 1];
                            a[n - 1] = a[at] = extreme;
                            same(a, a + n);
                            a[n - 1] = later;
                            a[at] = kept;
                        }
                    }
                }
            }
            for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<T>(low + static_cast<T>(i / (n / 100 + 1)));
            same(a, a + n);
            for (std::size_t i = 0; i < n; ++i) a[i] = static_cast<T>(high - static_cast<T>(i / (n / 100 + 1)));
            same(a, a + n);
        }
    }
}

#if defined(__unix__)
template<class T>
void guard_pages() {
    const auto page = static_cast<std::size_t>(sysconf(_SC_PAGESIZE));
    auto mem = static_cast<char*>(mmap(nullptr, page * 4, PROT_READ | PROT_WRITE,
                                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    CHECK(mem != MAP_FAILED);
    CHECK(mprotect(mem + page, page, PROT_NONE) == 0);
    CHECK(mprotect(mem + 3 * page, page, PROT_NONE) == 0);
    for (std::size_t n = 0; n <= 17 * 64 / sizeof(T) + 1; ++n) {
        auto a = reinterpret_cast<T*>(mem + page) - n;
        auto b = reinterpret_cast<T*>(mem + 3 * page) - n;
        std::fill_n(a, n, T{1});
        CHECK(vibes::find(a, a + n, T{}) == a + n);
        CHECK(vibes::count(a, a + n, T{}) == 0);
        std::iota(a, a + n, T{0});
        check_range(a, b, n);
        // Keep 255 out of the input so the last store ends at the guard.
        std::fill_n(a, n, T{7});
        CHECK(vibes::remove_copy(a, a + n, b, T{255}) == b + n);
    }
    CHECK(munmap(mem, page * 4) == 0);
}
#endif

void fallback_cases() {
    std::vector<unsigned char> bytes(130, 1);
    CHECK(vibes::find(bytes.begin(), bytes.end(), 257) == bytes.end());
    CHECK(vibes::count(bytes.begin(), bytes.end(), -255) == 0);
    std::vector<bool> flags(255, true);
    flags[99] = false;
    CHECK(vibes::find(flags.begin(), flags.end(), false) == flags.begin() + 99);
    CHECK(vibes::accumulate(flags.begin(), flags.end(), 1) == 255);
    volatile int v[48]{};
    CHECK(vibes::count(v, v + 48, 0) == 48);
    CHECK(vibes::accumulate(v, v + 48, 7) == 7);
    std::deque<int> d(4096, 1);
    d.back() = 0;
    CHECK(vibes::find(d.cbegin(), d.cend(), 0) == d.cend() - 1);
    CHECK(vibes::accumulate(d.cbegin(), d.cend(), 5) == 4100);
    std::forward_list<std::string> strings{"a", "bc", "d"};
    CHECK(*vibes::find(strings.begin(), strings.end(), "bc") == "bc");
    std::istringstream input("1 2 3 2 3");
    using stream = std::istream_iterator<int>;
    CHECK(vibes::count(stream{input}, stream{}, 2) == 2);
    std::array<float, 128> floats{};
    floats[3] = -0.0f;
    floats[4] = std::numeric_limits<float>::quiet_NaN();
    CHECK(vibes::count(floats.begin(), floats.end(), 0.0f) == 127);
    CHECK(!vibes::equal(floats.begin(), floats.end(), floats.begin()));
    int calls = 0;
    const auto yes = [&](auto...) { ++calls; return true; };
    CHECK(vibes::count_if(d.begin(), d.end(), yes) == 4096 && calls == 4096);
    calls = 0;
    CHECK(!vibes::equal(d.begin(), d.end(), d.begin(), d.end() - 1, yes) && calls == 0);
    CHECK(vibes::mismatch(d.begin(), d.end(), d.begin(), yes).first == d.end());
    vibes::vector<int> out;
    vibes::copy_if(d.begin(), d.end(), std::back_inserter(out), vibes::equal_to{0});
    CHECK(out == vibes::vector{0});

    std::vector<int> a(131), b;
    for (std::size_t i = 0; i < a.size(); ++i) a[i] = static_cast<int>(i % 3);
    b = a;
    auto last = vibes::remove(a.begin(), a.end(), a[0]);
    auto ref = std::remove(b.begin(), b.end(), b[0]);
    CHECK(std::equal(a.begin(), last, b.begin(), ref));
    a = b;
    vibes::replace(a.begin(), a.end(), a[0], a[2]);
    std::replace(b.begin(), b.end(), b[0], b[2]);
    CHECK(a == b);
}

void sequential() {
    vibes::vector<unsigned> a(1031), b(a.size());
    vibes::iota(a.begin(), a.end(), 1u);
    std::span<unsigned> s(a);
    CHECK(vibes::find(s.begin(), s.end(), 521u) == s.begin() + 520);
    vibes::fill(b.begin(), b.end(), 2u);
    CHECK(vibes::transform(a.begin(), a.end(), b.begin(), b.begin(), std::plus<>{}) == b.end());
    vibes::transform(b.begin(), b.end(), b.begin(), [](auto x) { return x - 2; });
    CHECK(a == b);
    CHECK(vibes::accumulate(a.begin(), a.end(), 0u) == std::accumulate(a.begin(), a.end(), 0u));
    CHECK(vibes::inner_product(a.begin(), a.end(), b.begin(), 0u) ==
          std::inner_product(a.begin(), a.end(), b.begin(), 0u));
    CHECK(vibes::accumulate(a.begin(), a.end(), 1, std::minus<>{}) == 1 - 1031 * 1032 / 2);
    std::array<double, 128> values{1e20, 1.0, -1e20, 5.0};
    CHECK(vibes::accumulate(values.begin(), values.end(), 0.0) == 5.0);
    int calls = 0;
    const auto custom = [&](unsigned x, unsigned y) { ++calls; return 3 * x + y; };
    const auto folded = vibes::accumulate(a.begin(), a.end(), 5u, custom);
    CHECK(calls == static_cast<int>(a.size()));
    CHECK(folded == std::accumulate(a.begin(), a.end(), 5u, custom));
    auto result = vibes::copy(a.begin() + 1, a.end(), a.begin());
    CHECK(result == a.end() - 1 && a.front() == 2);
    struct counter { int calls = 0; void operator()(unsigned) { ++calls; } };
    CHECK(vibes::for_each(a.begin(), a.end(), counter{}).calls == 1031);
}

} // namespace

int main() {
    long_extrema<std::int8_t>();
    long_extrema<std::uint8_t>();
    long_extrema<std::int16_t>();
    long_extrema<std::uint16_t>();
    long_extrema<std::int32_t>();
    long_extrema<std::uint32_t>();
    long_extrema<std::int64_t>();
    long_extrema<std::uint64_t>();
    integer_cases<std::int8_t>();
    integer_cases<std::uint8_t>();
    integer_cases<std::int16_t>();
    integer_cases<std::uint16_t>();
    integer_cases<std::int32_t>();
    integer_cases<std::uint32_t>();
    integer_cases<std::int64_t>();
    integer_cases<std::uint64_t>();
#if defined(__unix__)
    guard_pages<std::uint8_t>();
    guard_pages<std::uint16_t>();
    guard_pages<std::uint32_t>();
    guard_pages<std::uint64_t>();
#endif
    fallback_cases();
    sequential();
}
