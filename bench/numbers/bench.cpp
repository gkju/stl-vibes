// Reading numbers from text: vibes, std, and std::from_chars called directly.
// g++ -std=c++20 -O3 -march=native -Iinclude bench/numbers/bench.cpp -o numbers -pthread && ./numbers
#include <vibes/istream.hpp>
#include <vibes/numbers.hpp>

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

template<class T> void keep(const T& x) { asm volatile("" : : "r,m"(x) : "memory"); }

// Best of 9 batches, in ns per number.
template<class F>
double time(std::size_t numbers, F f) {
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
    return best / static_cast<double>(n) / static_cast<double>(numbers);
}

void print(const char* what, const char* numbers, double std_, double direct, double ours) {
    std::printf("%s,%s,%.2f,%.2f,%.2f,%.2f\n", what, numbers, std_, direct, ours, std_ / ours);
    std::fflush(stdout);
}

template<class T, class Std, class Ours>
void compare(const char* name, const char* numbers, const std::vector<std::string>& texts, Std from_std, Ours from_ours, bool streams = true) {
    print(name, numbers,
          time(texts.size(), [&] { for (const auto& s : texts) keep(from_std(s)); }),
          time(texts.size(), [&] { for (const auto& s : texts) { T x{}; std::from_chars(s.data(), s.data() + s.size(), x); keep(x); } }),
          time(texts.size(), [&] { for (const auto& s : texts) keep(from_ours(s)); }));
    if (!streams) return;

    std::string all;
    for (const auto& s : texts) all.append(s).append(1, ' ');
    const auto read_all = [&](auto stream) {
        return time(texts.size(), [&] {
            stream.clear();
            stream.seekg(0);
            T x, sum{};
            while (stream >> x) sum += x;
            keep(sum);
        });
    };
    const double direct = time(texts.size(), [&] {
        T x{}, sum{};
        for (const char *p = all.data(), *end = p + all.size(); p != end; ++p) {
            p = std::from_chars(p, end, x).ptr;
            sum += x;
        }
        keep(sum);
    });
    print("stream >>", numbers, read_all(std::istringstream(all)), direct, read_all(vibes::istringstream(all)));
}

int main() {
    std::thread([] {}).join(); // Some of the library is quicker in a program that never had a second thread.
    std::printf("call,numbers,std ns,from_chars ns,ours ns,speedup\n");
    std::mt19937_64 rng(1);
    const auto texts = [&](auto make) {
        std::vector<std::string> v;
        for (int i = 0; i < 1000; ++i) v.push_back(make());
        return v;
    };
    const auto digits = [&](int n) {
        long low = 1;
        for (int i = 1; i < n; ++i) low *= 10;
        return low + static_cast<long>(rng() % static_cast<std::uint64_t>(9 * low));
    };
    const auto as_int = [](const auto& s) { return std::stoi(s); };
    const auto our_int = [](const auto& s) { return vibes::stoi(s); };
    const auto as_long = [](const auto& s) { return std::stol(s); };
    const auto our_long = [](const auto& s) { return vibes::stol(s); };
    const auto as_double = [](const auto& s) { return std::stod(s); };
    const auto our_double = [](const auto& s) { return vibes::stod(s); };
    compare<int>("stoi", "1 digit", texts([&] { return std::to_string(rng() % 10); }), as_int, our_int);
    compare<int>("stoi", "3 digits", texts([&] { return std::to_string(digits(3)); }), as_int, our_int);
    compare<int>("stoi", "1 to 9 digits with signs", texts([&] { return std::to_string((rng() % 2 ? 1 : -1) * digits(1 + static_cast<int>(rng() % 9))); }), as_int, our_int);
    compare<long>("stol", "17 digits", texts([&] { return std::to_string(digits(17)); }), as_long, our_long);
    compare<long>("stol", "19 digits", texts([&] { return std::to_string(1000000000000000000 + static_cast<long>(rng() % 1000000000000000000)); }), as_long, our_long);
    const auto real = [&](const char* format, double x) { char b[64]; std::snprintf(b, sizeof b, format, x); return std::string(b); };
    compare<double>("stod", "two decimals", texts([&] { return real("%.2f", static_cast<double>(rng() % 100000) / 100); }), as_double, our_double);
    compare<double>("stod", "17 digits", texts([&] { return real("%.17g", static_cast<double>(rng() % 100000) / 997); }), as_double, our_double);
    compare<double>("stod", "17 digits and an exponent", texts([&] { return real("%.16e", static_cast<double>(rng()) * 1e-30); }), as_double, our_double);
    compare<double>("stod", "6 digits and an exponent", texts([&] { return real("%.5e", static_cast<double>(rng()) * 1e-30); }), as_double, our_double);
    compare<double>("stod", "zero", texts([&] { return std::string("0.0"); }), as_double, our_double);
    compare<int>("stoi", "the lowest int", texts([&] { return std::string("-2147483648"); }), as_int, our_int);
    compare<double>("stod", "infinity (left to std)", texts([&] { return std::string("inf"); }), as_double, our_double, false);
}
