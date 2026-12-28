#pragma once

#include "detail/number_text.hpp"

#include <climits>
#include <fstream>
#include <istream>
#include <locale>
#include <sstream>
#include <utility>

namespace vibes {

namespace detail::number_text {

// Reaches the protected read position that every streambuf has.
struct read_area : std::streambuf {
    static const char* begin(const std::streambuf& b) { return (b.*&read_area::gptr)(); }
    static const char* end(const std::streambuf& b) { return (b.*&read_area::egptr)(); }
    static void skip(std::streambuf& b, int n) { (b.*&read_area::gbump)(n); }
};

template<class T>
concept quick_number = quick_real<T> || std::same_as<T, short> || std::same_as<T, unsigned short> ||
    std::same_as<T, int> || std::same_as<T, unsigned> || std::same_as<T, long> || std::same_as<T, unsigned long> ||
    std::same_as<T, long long> || std::same_as<T, unsigned long long>;

// Reads a number that lies in the stream's buffer together with the character after
// it. Returns false and leaves the stream alone if anything is out of the ordinary.
template<quick_number T>
bool read_buffered(std::istream& in, T& out) {
    constexpr auto kinds = std::ios_base::skipws | std::ios_base::basefield;
    if (!in.good() || (in.flags() & kinds) != (std::ios_base::skipws | std::ios_base::dec)) return false;
    std::streambuf* const buffer = in.rdbuf();
    std::ostream* const tied = in.tie();
    if (tied && (tied->rdbuf() == buffer || tied->exceptions() != std::ios_base::goodbit)) return false;

    const char* const first = read_area::begin(*buffer);
    const char* const last = read_area::end(*buffer);
    const char* p = first;
    while (p != last && is_space(*p)) ++p;
    if (p == last) return false;
    T value;
    p = read(p, last, value);
    if (!p || p == last || p - first > INT_MAX) return false;
    // Streams differ in what they take from text such as 1e or 0x1.
    const char next = *p;
    if (is_digit(next) || static_cast<unsigned char>((next | 0x20) - 'a') < 26 || next == '.' || next == '+' || next == '-') return false;
    static const std::locale& classic = std::locale::classic();
    if (in.getloc() != classic) return false;

    if (tied) tied->flush();
    read_area::skip(*buffer, static_cast<int>(p - first));
    out = value;
    return true;
}

} // namespace detail::number_text

// in >> value, quicker for ordinary decimal numbers. For streams whose type is given, such as std::cin.
template<class T>
std::istream& read(std::istream& in, T& value) {
    if constexpr (detail::number_text::quick_number<T>)
        if (detail::number_text::read_buffered(in, value)) return in;
    return in >> value;
}

// A standard input stream whose own >> reads numbers that way. Code that receives it
// as a std::istream reads as before.
template<class Stream>
class with_number_input : public Stream {
public:
    using Stream::Stream;
    with_number_input() = default;
    with_number_input(with_number_input&& other) : Stream(std::move(other)) {}
    with_number_input& operator=(with_number_input&& other) {
        Stream::operator=(std::move(other));
        return *this;
    }

    template<class T> requires requires(Stream& in, T&& value) { in >> std::forward<T>(value); }
    with_number_input& operator>>(T&& value) {
        if constexpr (detail::number_text::quick_number<std::remove_reference_t<T>>)
            if (detail::number_text::read_buffered(*this, value)) return *this;
        static_cast<Stream&>(*this) >> std::forward<T>(value);
        return *this;
    }
    // Manipulators such as std::ws are templates, so they need their type spelled out.
    with_number_input& operator>>(std::istream& (*change)(std::istream&)) {
        change(*this);
        return *this;
    }
};

using ifstream = with_number_input<std::ifstream>;
using istringstream = with_number_input<std::istringstream>;
using fstream = with_number_input<std::fstream>;
using stringstream = with_number_input<std::stringstream>;

} // namespace vibes
