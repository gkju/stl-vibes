#include <vibes/memory.hpp>
#include "check.hpp"

#include <array>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <vector>

struct counted {
    static inline int live = 0;
    static inline int copies = 0;
    counted() { ++live; }
    counted(const counted&) {
        if (++copies == 5) throw std::runtime_error("copy");
        ++live;
    }
    ~counted() { --live; }
};

template<class T>
void check_fill(T value) {
    std::allocator<T> alloc;
    const auto base = alloc.allocate(134);
    auto p = base + 1;
    CHECK(vibes::uninitialized_fill_n(p, -1, value) == p);
    for (int n = 0; n <= 132; ++n) {
        CHECK(vibes::uninitialized_fill_n(p, n, value) == p + n);
        for (auto v = p; v != p + n; ++v) {
            CHECK(*v == value);
            if constexpr (std::floating_point<T>) CHECK(std::signbit(*v) == std::signbit(value));
        }
        CHECK(vibes::destroy_n(p, n) == p + n);
        CHECK(vibes::uninitialized_value_construct_n(p, n) == p + n);
        for (auto v = p; v != p + n; ++v) CHECK(*v == T{});
        vibes::destroy(p, p + n);
    }
    alloc.deallocate(base, 134);
}

void check_rollback() {
    std::allocator<counted> objects;
    auto q = objects.allocate(10);
    {
        counted value;
        try {
            vibes::uninitialized_fill(q, q + 10, value);
            CHECK(false);
        } catch (const std::runtime_error&) {
            CHECK(counted::live == 1);
        }
    }
    CHECK(counted::live == 0);
    objects.deallocate(q, 10);
}

int main() {
    check_fill<std::uint8_t>(239);
    check_fill<int>(-123);
    check_fill<double>(-0.0);
    std::allocator<int> alloc;
    int* p = alloc.allocate(8);
    std::array a{1, 2, 3, 4};
    CHECK(vibes::uninitialized_copy(a.begin(), a.end(), p) == p + 4);
    CHECK(vibes::uninitialized_move_n(p, 4, p + 4) == std::pair{p + 4, p + 8});
    CHECK(std::equal(p + 4, p + 8, a.begin()));
    CHECK(vibes::ranges::destroy(p, p + 8) == p + 8);
    const auto r = vibes::ranges::uninitialized_copy(a.begin(), a.end(), p, p + 2);
    CHECK(r.in == a.begin() + 2 && r.out == p + 2);
    vibes::ranges::destroy_n(p, 2);
    CHECK(vibes::uninitialized_construct_using_allocator(p, alloc, 3) == p && *p == 3);
    vibes::destroy_at(p);
    CHECK(vibes::ranges::construct_at(p, 7) == p && *p == 7);
    vibes::ranges::destroy_at(p);
#ifdef __cpp_lib_execution
    vibes::uninitialized_fill(std::execution::seq, p, p + 8, 2);
    CHECK(p[7] == 2);
    vibes::destroy(std::execution::seq, p, p + 8);
#endif
    alloc.deallocate(p, 8);
    check_rollback();
    return 0;
}
