#pragma once

#include <cfenv>
#include <cfloat>
#include <charconv>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <system_error>
#include <type_traits>
#if __has_include(<langinfo.h>)
#include <langinfo.h>
#else
#include <clocale>
#endif

// Reads decimal numbers in the common forms. Everything else is refused, and the
// caller then asks std, so that odd input and errors get std's answer.
namespace vibes::detail::number_text {

constexpr bool is_digit(char c) { return static_cast<unsigned char>(c - '0') < 10; }
constexpr bool is_space(char c) { return c == ' ' || (c >= '\t' && c <= '\r'); }

// Reads [+-]digits from [p, end) and returns the end of the number, or nullptr.
template<std::integral T>
const char* read(const char* p, const char* end, T& out) {
    if (p == end) return nullptr;
    const bool negative = *p == '-';
    if (negative && std::is_unsigned_v<T>) return nullptr; // Wraps around, or not, depending on the function.
    p += negative || *p == '+';
    const char* const digits = p;
    std::uint64_t n = 0;
    // 19 digits cannot overflow 64 bits, and std handles the few longer numbers.
    const char* const limit = end - p > 19 ? p + 19 : end;
    while (p != limit && is_digit(*p)) n = n * 10 + static_cast<std::uint64_t>(*p++ - '0');
    if (p == digits || (p != end && is_digit(*p))) return nullptr;
    if (n > static_cast<std::uint64_t>(std::numeric_limits<T>::max()) + negative) return nullptr;
    out = static_cast<T>(negative ? 0 - n : n);
    return p;
}

#if defined(__cpp_lib_to_chars) && FLT_EVAL_METHOD == 0 && !defined(__FAST_MATH__) && !defined(__RECIPROCAL_MATH__)
template<class T>
concept quick_real = std::same_as<T, float> || std::same_as<T, double>;
#else
template<class T>
concept quick_real = false;
#endif

// Reads up to 19 digits with or without a point. If they and the power of ten below
// them are exact as T, then one division rounds correctly, in any rounding mode.
template<quick_real T>
const char* read_short(const char* p, const char* end, bool negative, T& out) {
    static constexpr T powers[] = {T(1e0), T(1e1), T(1e2), T(1e3), T(1e4), T(1e5), T(1e6), T(1e7), T(1e8), T(1e9), T(1e10)};
    const char* const first = p;
    std::uint64_t n = 0;
    while (p != end && is_digit(*p) && p - first < 19) n = n * 10 + static_cast<std::uint64_t>(*p++ - '0');
    auto digits = p - first;
    std::ptrdiff_t below = 0;
    if (p != end && *p == '.') {
        const char* const point = p++;
        while (p != end && is_digit(*p) && digits < 19) {
            n = n * 10 + static_cast<std::uint64_t>(*p++ - '0');
            ++digits;
        }
        below = p - point - 1;
    }
    if (!digits || below > 10 || n >> std::numeric_limits<T>::digits) return nullptr;
    // More digits, an exponent, or a hexadecimal number.
    if (p != end && (is_digit(*p) || (*p | 0x20) == 'e' || (*p | 0x20) == 'x')) return nullptr;
    const T x = static_cast<T>(n);
    out = (negative ? -x : x) / powers[below];
    return p;
}

// Reads [+-]digits[.digits][e[+-]digits]. Subnormal results are refused, as
// functions differ in whether they report those as errors.
template<quick_real T>
const char* read(const char* p, const char* end, T& out) {
    if (p == end) return nullptr;
    const bool negative = *p == '-';
    p += negative || *p == '+';
    if (const char* stop = read_short(p, end, negative, out)) return stop;
    // Not a hexadecimal number, infinity or NaN.
    if (p == end || !(is_digit(*p) || (*p == '.' && end - p > 1 && is_digit(p[1])))) return nullptr;
    if (*p == '0' && end - p > 1 && (p[1] | 0x20) == 'x') return nullptr;
    if (std::fegetround() != FE_TONEAREST) return nullptr; // from_chars ignores the mode, strtod does not.
    T x;
    const auto [stop, error] = std::from_chars(p, end, x);
    if (error != std::errc()) return nullptr;
    if (x <= std::numeric_limits<T>::min()) {
        // Zero is fine if it was written as zero.
        for (; p != stop && (*p | 0x20) != 'e'; ++p)
            if (*p != '0' && *p != '.') return nullptr;
    }
    out = negative ? -x : x;
    return stop;
}

// Whether the C library writes decimals with a point, as in the "C" locale.
inline bool decimal_point() {
#if __has_include(<langinfo.h>)
    const char* point = nl_langinfo(RADIXCHAR);
#else
    const char* point = std::localeconv()->decimal_point;
#endif
    return point[0] == '.' && !point[1];
}

} // namespace vibes::detail::number_text
