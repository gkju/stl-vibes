#include <vibes/string.hpp>
#include "../sequence/check.hpp"

#include <cstring>
#include <map>
#include <memory>
#include <random>
#include <sstream>
#include <type_traits>
#include <unordered_set>
#include <vector>

// Each text sits at the end of its own allocation, so that a sanitizer sees a read past it.
struct exact {
    std::unique_ptr<char[]> bytes;
    std::size_t n;
    explicit exact(std::string_view s) : bytes(new char[s.size()]), n(s.size()) { if (n) std::memcpy(bytes.get(), s.data(), n); }
    operator std::string_view() const { return {bytes.get(), n}; }
};

template<class Text>
void compare(std::string_view text, std::string_view what) {
    const exact a(text), b(what);
    const std::string_view plain = a, w = b;
    const Text ours{plain};
    const auto n = text.size();
    for (std::size_t pos : {std::size_t{0}, std::size_t{1}, n / 2, n - 1, n, n + 1, std::string::npos}) {
        CHECK(ours.find(w, pos) == plain.find(w, pos));
        CHECK(ours.rfind(w, pos) == plain.rfind(w, pos));
        CHECK(ours.find_first_of(w, pos) == plain.find_first_of(w, pos));
        CHECK(ours.find_last_of(w, pos) == plain.find_last_of(w, pos));
        CHECK(ours.find_first_not_of(w, pos) == plain.find_first_not_of(w, pos));
        CHECK(ours.find_last_not_of(w, pos) == plain.find_last_not_of(w, pos));
        if (!w.empty()) {
            const char c = w[0];
            CHECK(ours.find(c, pos) == plain.find(c, pos));
            CHECK(ours.rfind(c, pos) == plain.rfind(c, pos));
            CHECK(ours.find_first_of(c, pos) == plain.find_first_of(c, pos));
            CHECK(ours.find_last_of(c, pos) == plain.find_last_of(c, pos));
            CHECK(ours.find_first_not_of(c, pos) == plain.find_first_not_of(c, pos));
            CHECK(ours.find_last_not_of(c, pos) == plain.find_last_not_of(c, pos));
        }
    }
}

void random_texts() {
    std::mt19937 rng(7);
    for (int trial = 0; trial < 12000; ++trial) {
        const std::size_t n = trial % 4 ? rng() % 200 : rng() % 1200;
        // Few letters give many near misses, all 256 bytes test the sign bit.
        const unsigned letters = trial % 3 == 0 ? 2 : trial % 3 == 1 ? 5 : 256;
        const auto byte = [&] { return static_cast<char>(letters == 256 ? rng() : 'a' + rng() % letters); };
        std::string text(n, 'z');
        if (trial % 5) for (auto& c : text) c = byte();
        std::string what(rng() % (trial % 7 ? 6 : 80), 'a');
        for (auto& c : what) c = byte();
        if (trial % 2 && n) { // One that occurs.
            const auto from = rng() % n;
            what = text.substr(from, 1 + rng() % 70);
        }
        compare<vibes::string_view>(text, what);
        if (trial % 8 == 0) compare<vibes::string>(text, what);
    }
}

// Long texts switch between memchr and the two-byte screen.
void long_texts() {
    std::mt19937 rng(11);
    for (int trial = 0; trial < 300; ++trial) {
        std::string text(rng() % 40000, 'x');
        for (std::size_t i = 0; i < text.size(); i += 1 + rng() % (trial % 2 ? 3000 : 30)) text[i] = 'n';
        for (std::string_view what : {"needle", "nx", "nxxxxn", "nee"}) {
            if (text.size() > 10 && trial % 3) text.replace(rng() % (text.size() - 6), std::min<std::size_t>(what.size(), 6), what);
            const exact a(text);
            const std::string_view plain = a;
            const vibes::string_view ours = plain;
            for (std::size_t pos : {std::size_t{0}, text.size() / 3}) {
                CHECK(ours.find(what, pos) == plain.find(what, pos));
                CHECK(ours.rfind(what, text.size() - pos) == plain.rfind(what, text.size() - pos));
            }
        }
    }
}

std::size_t takes_std(const std::string& s) { return s.size(); }
std::size_t takes_view(vibes::string_view s) { return s.size(); }
void appends(std::string& s) { s += '!'; }

void used_as_std() {
    static_assert(sizeof(vibes::string) == sizeof(std::string));
    static_assert(std::is_nothrow_move_constructible_v<vibes::string> && std::is_nothrow_move_assignable_v<vibes::string>);
    static_assert(std::is_trivially_copyable_v<vibes::string_view>);
    static_assert(std::ranges::view<vibes::string_view> && std::ranges::borrowed_range<vibes::string_view>);
    static_assert(vibes::string_view("one, two").find(", ") == 3 && vibes::string_view("  a ").find_last_not_of(' ') == 2);

    vibes::string s = "path/to/file.txt";
    CHECK(s.rfind('/') == 7 && s.rfind("to") == 5 && s.find("to", 6) == vibes::string::npos);
    CHECK(s.find("filter", 0, 3) == 8 && s.find(std::string("file")) == 8 && s.find_first_of("./") == 4);
    vibes::string t = s.substr(8);
    CHECK(t == "file.txt" && "file.txt" == t && t != s && t < s && s + "x" == std::string(s) + "x");
    t = s + '/' + t;
    t = std::string("abc");
    t = "abc";
    t = 'a';
    t = {'a', 'b'};
    t = std::string_view("abc");
    t = {};
    CHECK(t.empty());
    vibes::string& same = (t = "abc");
    same += "def";
    appends(t);
    CHECK(t == "abcdef!" && takes_std(t) == 7 && takes_view(t) == 7 && takes_view("ab") == 2 && takes_view(std::string("abc")) == 3);
    std::string back = t;
    std::string moved = std::move(t);
    CHECK(back == moved);
    std::string_view v = s;
    CHECK(vibes::string(v) == s && vibes::string(3, 'x') == "xxx" && vibes::string(v.begin(), v.end()) == s);
    CHECK(std::hash<vibes::string>{}(s) == std::hash<std::string>{}(s));
    std::unordered_set<vibes::string> set{s, "b"};
    std::map<vibes::string, int> map{{s, 1}};
    CHECK(set.count("b") && map[s] == 1);
    std::stringstream io;
    io << s << ' ' << vibes::string_view("view");
    vibes::string word, line;
    io >> word;
    std::getline(io, line);
    CHECK(word == s && line == " view");
    vibes::wstring wide = L"wide text";
    CHECK(wide.find(L"text") == 5 && wide.find_last_of(L"d") == 2);
    vibes::pmr::string pooled("abc", std::pmr::new_delete_resource());
    CHECK(pooled.find("c") == 2);
    std::vector<vibes::string> words(3, s);
    words.emplace_back("x");
    CHECK(words[3] == "x");
#ifdef __cpp_lib_format
    CHECK(std::format("{:>4}|{}", vibes::string("ab"), vibes::string_view("c")) == "  ab|c");
#endif
#if __cplusplus > 202002L
    CHECK(s.contains("file") && s.contains('.') && !s.contains("files"));
#endif
}

int main() {
    random_texts();
    long_texts();
    used_as_std();
}
