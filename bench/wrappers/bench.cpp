// vibes::any and vibes::function against std's.
// g++ -std=c++20 -O3 -march=native -Iinclude bench/wrappers/bench.cpp -o wrappers && ./wrappers
#include <vibes/any.hpp>
#include <vibes/function.hpp>

#include <algorithm>
#include <any>
#include <array>
#include <chrono>
#include <cstdio>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <vector>

template<class T> void keep(const T& x) { asm volatile("" : : "r,m"(x) : "memory"); }

// Best of 9 batches, in ns per element.
template<class F>
double time(std::size_t elements, F f) {
    using clock = std::chrono::steady_clock;
    const auto run = [&](std::size_t n) {
        const auto start = clock::now();
        for (std::size_t i = 0; i < n; ++i) f();
        return std::chrono::duration<double, std::nano>(clock::now() - start).count();
    };
    std::size_t n = 1;
    while (run(n) < 1e6) n *= 2;
    double best = 1e300;
    for (int i = 0; i < 9; ++i) best = std::min(best, run(n));
    return best / n / elements;
}

template<class Std, class Ours, class Value, class Use>
void compare(const char* type, const char* what, Value value, Use use) {
    const auto row = [&](const char* step, std::size_t count, auto run) {
        const double a = run.template operator()<Std>(), b = run.template operator()<Ours>();
        std::printf("%s,%s,%s,%zu,%.2f,%.2f,%.2f\n", type, what, step, count, a, b, a / b);
        std::fflush(stdout);
    };
    row("make, use and destroy", 1, [&]<class T> {
        return time(1000, [&] { for (int i = 0; i < 1000; ++i) { T x(value); asm volatile("" : : : "memory"); keep(use(x)); } });
    });
    for (std::size_t count : {100, 10000, 1000000}) {
        const auto filled = [&]<class T> { return std::vector<T>(count, T(value)); };
        row("grow a vector", count, [&]<class T> {
            return time(count, [&] { std::vector<T> v; for (std::size_t i = 0; i < count; ++i) v.emplace_back(value); keep(v); });
        });
        row("copy a vector", count, [&]<class T> {
            const auto v = filled.template operator()<T>();
            return time(count, [&] { auto w = v; keep(w); });
        });
        row("use in order", count, [&]<class T> {
            const auto v = filled.template operator()<T>();
            return time(count, [&] { long sum = 0; for (const auto& x : v) sum += use(x); keep(sum); });
        });
        row("use in random order", count, [&]<class T> {
            const auto v = filled.template operator()<T>();
            std::vector<unsigned> order(count);
            for (std::size_t i = 0; i < count; ++i) order[i] = static_cast<unsigned>(i);
            std::shuffle(order.begin(), order.end(), std::mt19937(1));
            return time(count, [&] { long sum = 0; for (auto i : order) sum += use(v[i]); keep(sum); });
        });
        row("reverse a vector", count, [&]<class T> {
            auto v = filled.template operator()<T>();
            return time(count, [&] { std::reverse(v.begin(), v.end()); keep(v); });
        });
    }
}

template<std::size_t Longs>
struct capture {
    std::array<long, Longs> a{1};
    long operator()(long x) const { return x + a[0] + a[Longs - 1]; }
};

template<class Value> void functions(const char* what, Value v) {
    compare<std::function<long(long)>, vibes::function<long(long)>>("function", what, v, [](const auto& f) { return f(1); });
}
template<class T> const T* get(const std::any& a) { return std::any_cast<T>(&a); }
template<class T> const T* get(const vibes::any& a) { return vibes::any_cast<T>(&a); }
template<class Value> void anys(const char* what, Value v) {
    compare<std::any, vibes::any>("any", what, v, [](const auto& a) { return *reinterpret_cast<const unsigned char*>(get<Value>(a)); });
}

int main() {
    std::printf("type,value,step,count,std ns,ours ns,speedup\n");
    functions("8 byte capture", capture<1>{});
    functions("16 byte capture", capture<2>{});
    functions("32 byte capture", capture<4>{});
    functions("40 byte capture", capture<5>{});
    functions("shared_ptr capture", [p = std::make_shared<long>(1)](long x) { return *p + x; });
    anys("int", 1);
    anys("short string", std::string("short"));
    anys("24 byte struct", std::array<double, 3>{});
    anys("40 byte struct", std::array<double, 5>{});
}
