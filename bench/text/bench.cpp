// Text searches of vibes::string_view, std::string_view and plain loops.
// g++ -std=c++20 -O3 -march=native -Iinclude bench/text/bench.cpp -o text && ./text
#include <vibes/string.hpp>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

using std::size_t;
constexpr size_t npos = std::string_view::npos;

// Without library calls. The compiler may vectorise what it can.
struct loops : std::string_view {
    using std::string_view::string_view;
    loops(std::string_view s) : std::string_view(s) {}
    size_t find(std::string_view w, size_t pos = 0) const {
#ifdef __GLIBC__
        const auto* at = static_cast<const char*>(memmem(data() + pos, size() - pos, w.data(), w.size()));
        return at ? at - data() : npos;
#else
        return std::string_view::find(w, pos);
#endif
    }
    size_t rfind(std::string_view w) const {
        for (size_t i = size() - w.size() + 1; w.size() <= size() && i-- > 0;)
            if (data()[i] == w[0] && !std::memcmp(data() + i, w.data(), w.size())) return i;
        return npos;
    }
    size_t rfind(char c) const {
        for (size_t i = size(); i-- > 0;) if (data()[i] == c) return i;
        return npos;
    }
    template<bool Not> size_t first(std::string_view set, size_t pos) const {
        bool in[256] = {};
        for (unsigned char c : set) in[c] = true;
        for (size_t i = pos; i < size(); ++i) if (in[static_cast<unsigned char>(data()[i])] != Not) return i;
        return npos;
    }
    size_t find_first_of(std::string_view set, size_t pos = 0) const { return first<false>(set, pos); }
    size_t find_first_not_of(std::string_view set, size_t pos = 0) const { return first<true>(set, pos); }
    size_t find_last_not_of(std::string_view set) const {
        bool in[256] = {};
        for (unsigned char c : set) in[c] = true;
        for (size_t i = size(); i-- > 0;) if (!in[static_cast<unsigned char>(data()[i])]) return i;
        return npos;
    }
};

template<class T> void keep(const T& x) { asm volatile("" : : "r,m"(x) : "memory"); }

// Best of 9 batches, in ns per call.
template<class F>
double time(size_t calls, F f) {
    using clock = std::chrono::steady_clock;
    const auto run = [&](size_t n) {
        const auto start = clock::now();
        for (size_t i = 0; i < n; ++i) f();
        return std::chrono::duration<double, std::nano>(clock::now() - start).count();
    };
    size_t n = 1;
    while (run(n) < 1e6) n *= 2;
    double best = 1e300;
    for (int i = 0; i < 9; ++i) best = std::min(best, run(n));
    return best / n / calls;
}

// 'op' searches one text. For latency, each call waits for the answer to the one before.
template<class Text, class Op>
void timed(const std::vector<std::string>& texts, Op op, double (&out)[2]) {
    std::vector<Text> views;
    for (const auto& s : texts) views.emplace_back(std::string_view(s));
    out[0] = time(views.size(), [&] { size_t sum = 0; for (const auto& v : views) sum += op(v); keep(sum); });
    out[1] = time(views.size(), [&] {
        size_t last = 0;
        for (const auto& v : views) {
            size_t none = last;
            asm volatile("and $0, %0" : "+r"(none) : : "cc"); // Always 0, but neither the compiler nor the CPU knows.
            last = op(Text(std::string_view(v.data() + none, v.size())));
        }
        keep(last);
    });
}

template<class Op>
void row(const char* name, size_t length, const std::vector<std::string>& texts, Op op) {
    double std_[2], plain[2], ours[2];
    timed<std::string_view>(texts, op, std_);
    timed<loops>(texts, op, plain);
    timed<vibes::string_view>(texts, op, ours);
    std::printf("%s,%zu,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f\n", name, length, std_[0], plain[0], ours[0],
                std_[1], plain[1], ours[1], std_[0] / ours[0], std_[1] / ours[1]);
    std::fflush(stdout);
}

int main() {
    std::mt19937 rng(1);
    const char* words[] = {"the", "quick", "other", "there", "then", "brown", "fox", "jumps", "over", "lazy",
                           "these", "tree", "and", "with", "string", "library", "of", "a", "to", "in"};
    const auto prose = [&](size_t n) {
        std::string s;
        while (s.size() < n) s.append(words[rng() % 20]).append(rng() % 9 ? " " : ", ");
        s.resize(n);
        return s;
    };
    std::printf("search,length,std ns,plain ns,ours ns,std dependent ns,plain dependent ns,ours dependent ns,speedup,dependent speedup\n");
    for (size_t length : {8, 16, 32, 64, 128, 256, 1024, 4096, 65536}) {
        // Lengths vary by a quarter, so that the branches are not learnt by heart.
        const auto texts = [&](auto make) {
            std::vector<std::string> v;
            for (size_t i = 0; i < std::max<size_t>(16, std::min<size_t>(1024, 65536 / length)); ++i) v.push_back(make(length - rng() % (length / 4)));
            return v;
        };
        const auto plain = texts(prose);
        row("find a word that is absent (common first letter)", length, plain, [](const auto& s) { return s.find(std::string_view("theory")); });
        row("find a word that is absent (rare first letter)", length, plain, [](const auto& s) { return s.find(std::string_view("Zebra")); });
        row("find a word somewhere", length, texts([&](size_t n) { auto s = prose(n); s.replace(rng() % (n - 4), 4, "thud"); return s; }),
            [](const auto& s) { return s.find(std::string_view("thud")); });
        row("find comma and space", length, plain, [](const auto& s) { return s.find(std::string_view(", ")); });
        row("rfind a word somewhere", length, texts([&](size_t n) { auto s = prose(n); s.replace(rng() % (n - 4), 4, "thud"); return s; }),
            [](const auto& s) { return s.rfind(std::string_view("thud")); });
        row("rfind a letter somewhere", length, texts([&](size_t n) { auto s = prose(n); s[rng() % n] = '/'; return s; }),
            [](const auto& s) { return s.rfind('/'); });
        row("find_first_of 2 somewhere", length, texts([&](size_t n) { auto s = prose(n); s[rng() % n] = ';'; return s; }),
            [](const auto& s) { return s.find_first_of(std::string_view(";=")); });
        row("find_first_of 10 somewhere", length, texts([&](size_t n) { auto s = prose(n); s[rng() % n] = '0' + rng() % 10; return s; }),
            [](const auto& s) { return s.find_first_of(std::string_view("0123456789")); });
        row("trim both ends (0 to 2 spaces)", length, texts([&](size_t n) { auto s = prose(n); s[0] = s[n - 1] = 'x'; if (rng() % 2) s[0] = ' '; if (rng() % 2) s[n - 1] = ' '; return s; }),
            [](const auto& s) { return s.find_first_not_of(std::string_view(" \t\r\n")) + s.find_last_not_of(std::string_view(" \t\r\n")); });
        row("skip leading spaces (half the text)", length, texts([&](size_t n) { return std::string(n / 2, ' ') + prose(n - n / 2); }),
            [](const auto& s) { return s.find_first_not_of(std::string_view(" \t\r\n")); });
        row("split into words (whole text)", length, plain, [](const auto& s) {
            size_t sum = 0;
            for (size_t i = 0; (i = s.find_first_of(std::string_view(" \t\n"), i)) != npos; ++i) sum += i;
            return sum;
        });
    }
}
