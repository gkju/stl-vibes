// records <width in bytes> <fresh|repeat|written> <rounds> <size>...
// Size 0 mixes lengths 2 to 32. See records.md for the compilation flags.
#include <vibes/sort.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <numeric>
#include <random>
#include <string_view>
#include <vector>

namespace {

enum class input { fresh, repeat, written };
enum class method { standard, control, vibes };
constexpr const char* patterns[] = {"random", "sorted", "reversed", "few"};

template<int Bytes>
using record = std::array<std::uint32_t, Bytes / 4>;

constexpr auto before = [](const auto& a, const auto& b) { return a.front() < b.front(); };

template<method M, class T>
[[gnu::noinline]] void batch(T* out, const T* source, const std::vector<unsigned>& lengths) {
    for (auto n : lengths) {
        if (source) {
            std::copy_n(source, n, out);
            source += n;
        }
        if constexpr (M == method::vibes) vibes::sort(out, out + n, before);
        else std::sort(out, out + n, before);
        out += n;
    }
    asm volatile("" : : "r"(out) : "memory");
}

template<class T>
void check(const T* a, const T* source, const std::vector<unsigned>& lengths) {
    std::vector<bool> seen;
    for (auto n : lengths) {
        if (!std::is_sorted(a, a + n, before)) std::abort();
        seen.assign(n, false);
        for (auto p = a; p != a + n; ++p) {
            const auto id = p->back();
            if (id >= n || seen[id] || *p != source[id]) std::abort();
            seen[id] = true;
        }
        a += n;
        source += n;
    }
}

double median(std::vector<double>& values) {
    std::sort(values.begin(), values.end());
    return (values[values.size() / 2] + values[(values.size() - 1) / 2]) / 2;
}

template<class T>
void measure(unsigned n, int pattern, input mode, unsigned rounds) {
    using clock = std::chrono::steady_clock;
    const auto run = std::array{batch<method::standard, T>, batch<method::control, T>, batch<method::vibes, T>};
    std::mt19937_64 rng(1979 + n * 31 + pattern);
    std::vector<unsigned> lengths(std::max(1u, 32768 / (n ? n : 17)));
    std::vector<T> source, work;
    std::array<int, 3> order{0, 1, 2};
    std::vector<double> standard, candidate, speed, control;
    for (std::size_t r = 0; r <= rounds; ++r) {
        if (r == 0 || mode != input::repeat) {
            for (auto& length : lengths) length = n ? n : 2 + rng() % 31;
            source.resize(std::accumulate(lengths.begin(), lengths.end(), std::size_t{}));
            work.resize(source.size());
            auto* p = source.data();
            for (auto length : lengths) {
                if (mode == input::repeat && n && p != source.data()) {
                    p = std::copy_n(source.data(), n, p);
                    continue;
                }
                for (unsigned i = 0; i < length; ++i, ++p) {
                    for (auto& field : *p) field = rng();
                    if (pattern == 1) p->front() = i;
                    if (pattern == 2) p->front() = length - i;
                    if (pattern == 3) p->front() %= 7;
                    p->back() = i;
                }
            }
        }
        std::shuffle(order.begin(), order.end(), rng);
        double ns[3];
        for (int i : order) {
            if (mode != input::written) work = source;
            auto start = clock::now();
            run[i](work.data(), mode == input::written ? source.data() : nullptr, lengths);
            ns[i] = std::chrono::duration<double, std::nano>(clock::now() - start).count() / lengths.size();
            if (!r) check(work.data(), source.data(), lengths);
        }
        if (r) {
            standard.push_back(ns[0]);
            candidate.push_back(ns[2]);
            speed.push_back(ns[0] / ns[2]);
            control.push_back(ns[0] / ns[1]);
        }
    }
    std::printf("%zu,%u,%s,%.5f,%.5f,%.7f,%.7f\n", sizeof(T), n, patterns[pattern],
                median(standard), median(candidate), median(speed), median(control));
}

unsigned number(std::string_view text) {
    unsigned n;
    auto end = text.data() + text.size();
    auto [p, ec] = std::from_chars(text.data(), end, n);
    if (ec != std::errc{} || p != end) std::exit(2);
    return n;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 5) return 2;
    const unsigned bytes = number(argv[1]), rounds = number(argv[3]);
    const std::string_view name = argv[2];
    if (!rounds || bytes < 8 || bytes > 32 || bytes % 4) return 2;
    input mode;
    if (name == "fresh") mode = input::fresh;
    else if (name == "repeat") mode = input::repeat;
    else if (name == "written") mode = input::written;
    else return 2;

    constexpr std::array cases{measure<record<8>>, measure<record<12>>, measure<record<16>>,
                               measure<record<20>>, measure<record<24>>, measure<record<28>>, measure<record<32>>};
    for (int i = 4; i < argc; ++i) {
        auto n = number(argv[i]);
        for (int p = 0; p < 4; ++p) cases[(bytes - 8) / 4](n, p, mode, rounds);
    }
}
