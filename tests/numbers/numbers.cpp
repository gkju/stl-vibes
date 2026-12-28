#include <vibes/istream.hpp>
#include <vibes/numbers.hpp>
#include "../sequence/check.hpp"

#include <bit>
#include <cerrno>
#include <cfenv>
#include <clocale>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

template<class T>
bool same(T a, T b) {
    if constexpr (std::is_floating_point_v<T>)
        return (std::isnan(a) && std::isnan(b)) || (a == b && std::signbit(a) == std::signbit(b));
    else return a == b;
}

// What a call returned or threw, how much it read, and errno.
template<class T>
struct outcome {
    T value{};
    std::string error;
    std::size_t used = 777;
    int number = 0;
    bool operator==(const outcome& o) const {
        return same(value, o.value) && error == o.error && used == o.used && number == o.number;
    }
};

template<class F>
auto run(F f) {
    outcome<decltype(f(nullptr))> r;
    errno = 5;
    try { r.value = f(&r.used); }
    catch (const std::invalid_argument& e) { r.error = std::string("invalid ") + e.what(); }
    catch (const std::out_of_range& e) { r.error = std::string("range ") + e.what(); }
    r.number = errno;
    return r;
}

#define SAME_CALL(name, ...) \
    if (!(run([&](std::size_t* used) { return vibes::name(s, used __VA_OPT__(,) __VA_ARGS__); }) == \
          run([&](std::size_t* used) { return std::name(s, used __VA_OPT__(,) __VA_ARGS__); }))) { \
        std::cerr << #name << " differs on \"" << s << "\"\n"; \
        std::abort(); \
    }

void compare_strings(const std::string& s) {
    SAME_CALL(stoi) SAME_CALL(stol) SAME_CALL(stoll) SAME_CALL(stoul) SAME_CALL(stoull)
    SAME_CALL(stof) SAME_CALL(stod) SAME_CALL(stold)
    SAME_CALL(stoi, 0) SAME_CALL(stol, 16) SAME_CALL(stoul, 8) SAME_CALL(stoull, 36)
}

// Reads all of the text as T, going on after failures, and notes every step.
template<class T, class In, class Read>
std::string steps(In& in, Read read) {
    std::ostringstream log;
    log << std::hexfloat;
    for (int i = 0; i < 12; ++i) {
        T value = static_cast<T>(42);
        read(in, value);
        log << value << '/' << in.rdstate() << '/';
        const bool ended = in.eof();
        in.clear();
        log << in.tellg() << ' ';
        if (ended) break;
        if (i % 3 == 2) in.get();
    }
    return log.str();
}

template<class T>
void compare_stream(const std::string& s, std::ios_base::fmtflags flags = std::ios_base::skipws | std::ios_base::dec,
                    const std::locale& locale = std::locale::classic()) {
    std::istringstream a(s), b(s);
    vibes::istringstream c(s);
    for (std::istream* in : std::initializer_list<std::istream*>{&a, &b, &c}) {
        in->flags(flags);
        in->imbue(locale);
    }
    const auto expected = steps<T>(a, [](auto& in, T& x) { in >> x; });
    const auto free = steps<T>(b, [](auto& in, T& x) { vibes::read(in, x); });
    const auto member = steps<T>(c, [](auto& in, T& x) { in >> x; });
    if (free != expected || member != expected) {
        std::cerr << "stream of " << typeid(T).name() << " differs on \"" << s << "\"\n" << expected << '\n' << free << '\n' << member << '\n';
        std::abort();
    }
}

template<class... Extra>
void compare_streams(const std::string& s, const Extra&... extra) {
    compare_stream<short>(s, extra...);
    compare_stream<unsigned short>(s, extra...);
    compare_stream<int>(s, extra...);
    compare_stream<unsigned>(s, extra...);
    compare_stream<long>(s, extra...);
    compare_stream<unsigned long long>(s, extra...);
    compare_stream<float>(s, extra...);
    compare_stream<double>(s, extra...);
    compare_stream<long double>(s, extra...);
    compare_stream<bool>(s, extra...);
    compare_stream<char>(s, extra...);
}

const std::vector<std::string> awkward = {
    "", " ", "+", "-", ".", "e", "+-1", "-+1", "--1", "- 1", "0", "-0", "+0", "00", "007", "-007", "0x10", "0X1p3", "-0x1.8p1", "0x", "010", "08",
    "1", " 12", "\t\n\v\f\r 12", "12 ", "12abc", "12.5", "12,5", "1,234", "1e5", "1E5", "1e+5", "1e-5", "1e", "1e+", "1e5.5", "1.e2", ".5", "-.5", "5.", "-5.", ".e1",
    "1..2", "1.2.3", "inf", "-inf", "INFINITY", "nan", "-nan", "nan(12)", "infx", "in", "1f", "1p3", "1_000", "1'000",
    "32767", "32768", "-32768", "-32769", "65535", "65536", "-1", "-65535", "2147483647", "2147483648", "-2147483648", "-2147483649", "4294967295", "4294967296",
    "-4294967295", "9223372036854775807", "9223372036854775808", "-9223372036854775808", "-9223372036854775809", "18446744073709551615", "18446744073709551616",
    "-18446744073709551615", "-18446744073709551616", "99999999999999999999999999", "0000000000000000000000000000012", "999999999999999999", "1000000000000000000",
    "1e308", "1.7976931348623157e308", "1.7976931348623158e308", "1.7976931348623159e308", "1e309", "-1e309", "1e99999", "1e-99999", "0e99999", "0.0e-99999", "1e99999999999999999999",
    "2.2250738585072014e-308", "2.2250738585072013e-308", "2.2250738585072011e-308", "2.2250738585072012e-308", "4.9e-324", "2.4e-324", "2.5e-324", "1e-310", "-1e-310",
    "3.4028235e38", "3.4028236e38", "3.40282357e38", "1.17549435e-38", "1.17549429e-38", "1.1754942e-38", "1e-45", "7e-46", "1e-50", "1e40",
    "0.1", "0.2", "0.3", "9007199254740993", "9007199254740992.5", "9007199254740993.0000000000000000000000000000000000000001",
    "1.00000005960464477539062500000000000000000000000000000001", "1.000000059604644775390625", "0.000000000000000000000000000000000000000000001", "123456789012345678901234567890.5",
    std::string("12\0" "34", 5), std::string("1.5\0" "2", 5), std::string("\0" "1", 2), "12\xa0", "\xa0" "12", "\xc2\xa0" "12", "1.5\xe2\x82\xac",
};

std::string random_number(std::mt19937_64& rng) {
    std::string s;
    switch (rng() % 6) {
    case 0: s = std::to_string(static_cast<long long>(rng()) >> (rng() % 64)); break;
    case 1: s = std::to_string(rng() >> (rng() % 64)); break;
    case 2: { char b[64]; std::snprintf(b, 64, "%.*g", static_cast<int>(rng() % 20), std::bit_cast<double>(rng())); s = b; break; }
    case 3: { char b[64]; std::snprintf(b, 64, "%.*f", static_cast<int>(rng() % 9), static_cast<double>(static_cast<long>(rng() % 2000000) - 1000000) / 997); s = b; break; }
    case 4: { char b[64]; std::snprintf(b, 64, "%.*g", static_cast<int>(rng() % 12), static_cast<double>(std::bit_cast<float>(static_cast<unsigned>(rng())))); s = b; break; }
    default: for (auto n = rng() % 9; n; --n) s += "0123456789+-.eExX, \nai"[rng() % 22];
    }
    if (rng() % 4 == 0) s.insert(rng() % (s.size() + 1), 1, " 0.-+e5,xz"[rng() % 10]);
    return s;
}

// Short decimals take their own path: up to 19 digits with the point anywhere.
void short_decimals(std::mt19937_64& rng, int count) {
    for (int i = 0; i < count; ++i) {
        std::string s = std::to_string(rng() >> (rng() % 64));
        s.insert(rng() % (s.size() + 1), 1, '.');
        if (rng() % 2) s.insert(0, 1, '-');
        SAME_CALL(stof) SAME_CALL(stod)
        compare_stream<float>(s + ' ');
        compare_stream<double>(s + ' ');
    }
}

struct comma : std::numpunct<char> {
    char do_decimal_point() const override { return ','; }
    char do_thousands_sep() const override { return '.'; }
    std::string do_grouping() const override { return "\3"; }
};

void all(std::mt19937_64& rng, int count) {
    for (const auto& s : awkward) {
        compare_strings(s);
        for (const char* after : {"", " ", " 7 ", "\n8,9", "x 1", ";3;"}) compare_streams(s + after);
    }
    for (int i = 0; i < count; ++i) {
        const auto s = random_number(rng);
        compare_strings(s);
        std::string text;
        for (int n = 0; n < 5; ++n) text += random_number(rng) + " \n,;\t"[rng() % 5];
        compare_streams(text);
    }
}

// Hands out the text in small pieces, so that numbers are cut in two.
struct pieces : std::streambuf {
    std::string text;
    std::size_t at = 0, size;
    pieces(std::string t, std::size_t n) : text(std::move(t)), size(n) {}
    int_type underflow() override {
        if (at == text.size()) return traits_type::eof();
        const auto n = std::min(size, text.size() - at);
        setg(text.data() + at, text.data() + at, text.data() + at + n);
        at += n;
        return traits_type::to_int_type(*gptr());
    }
};

struct counts : std::stringbuf {
    int flushes = 0;
    int sync() override { ++flushes; return 0; }
};

void streams() {
    std::mt19937_64 rng(5);
    std::string text;
    for (int i = 0; i < 300; ++i) text += std::to_string(static_cast<int>(rng()) >> (rng() % 30)) + (rng() % 9 ? " " : "\n  ");
    for (std::size_t size : {1, 2, 3, 7, 64}) {
        pieces a(text, size), b(text, size);
        std::istream x(&a), y(&b);
        int v, w;
        while (x >> v) CHECK(vibes::read(y, w) && v == w);
        CHECK(!vibes::read(y, w) && x.rdstate() == y.rdstate());
    }

    // The tied stream is flushed once per read, also when std does the reading.
    counts out;
    std::ostream tied(&out);
    vibes::istringstream in("1 2.5 x");
    in.tie(&tied);
    int i = 0;
    double d = 0;
    in >> i >> d;
    CHECK(i == 1 && d == 2.5 && out.flushes == 2);
    in >> i;
    CHECK(in.fail() && i == 0 && out.flushes == 3);

    vibes::istringstream mixed("10 ff word 3.5   z 12");
    std::string word;
    char z = 0;
    int hex = 0;
    mixed >> i >> std::hex >> hex >> std::dec >> word >> d >> std::ws >> z >> i;
    CHECK(i == 12 && hex == 255 && word == "word" && d == 3.5 && z == 'z' && mixed.eof());
    vibes::istringstream moved = std::move(mixed);
    moved.clear();
    moved.str("4 5");
    CHECK(moved >> i >> d && i == 4 && d == 5);

    std::istringstream throwing("x");
    throwing.exceptions(std::ios_base::failbit);
    try { vibes::read(throwing, i); CHECK(false); } catch (const std::ios_base::failure&) {}

    using ios = std::ios_base;
    const std::locale german(std::locale::classic(), new comma);
    for (const auto& s : awkward) {
        compare_streams(s + " 11 12", ios::skipws | ios::hex);
        compare_streams(s + " 11 12", ios::skipws | ios::oct);
        compare_streams(s + " 11 12", ios::skipws);
        compare_streams(s + " 11 12", ios::dec);
        compare_streams(s + " 1.234 1,5 1.2.3 ", ios::skipws | ios::dec, german);
    }
}

int main() {
    std::mt19937_64 rng(9);
    all(rng, 20000);
    short_decimals(rng, 100000);
    streams();
    for (int mode : {FE_UPWARD, FE_DOWNWARD, FE_TOWARDZERO}) {
        std::fesetround(mode);
        all(rng, 1000);
        short_decimals(rng, 20000);
    }
    std::fesetround(FE_TONEAREST);
    // A C locale with a decimal comma changes stod but not streams.
    int tried = 0;
    for (const char* name : {"de_DE.UTF-8", "de_DE", "fr_FR.UTF-8", "pl_PL.UTF-8"}) {
        if (!std::setlocale(LC_ALL, name)) continue;
        ++tried;
        CHECK(vibes::stod("1,5") == 1.5 && vibes::stod("1.5") == 1);
        all(rng, 1000);
    }
    std::setlocale(LC_ALL, "C");
    if (!tried) std::cout << "no locale with a decimal comma installed\n";
}
