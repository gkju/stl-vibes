#pragma once

#include "detail/number_text.hpp"

#include <cstddef>
#include <string>

// std::stoi and its relatives, for ordinary decimal numbers without the detour through
// the C library. Other bases, odd input and errors go to std, so results and exceptions
// are the same.
namespace vibes {

using std::stold;

namespace detail::number_text {
template<class T, class Std>
T from_string(const std::string& text, std::size_t* used, Std ask_std) {
    const char* const first = text.data();
    const char* const last = first + text.size();
    const char* p = first;
    while (p != last && is_space(*p)) ++p;
    T value;
    if (const char* end = read(p, last, value)) {
        if (used) *used = static_cast<std::size_t>(end - first);
        return value;
    }
    return ask_std();
}

template<class T, class Std>
T real_from_string(const std::string& text, std::size_t* used, Std ask_std) {
    if constexpr (quick_real<T>)
        if (decimal_point()) return from_string<T>(text, used, ask_std);
    return ask_std();
}
} // namespace detail::number_text

inline int stoi(const std::string& s, std::size_t* used = nullptr, int base = 10) {
    const auto ask_std = [&] { return std::stoi(s, used, base); };
    return base == 10 ? detail::number_text::from_string<int>(s, used, ask_std) : ask_std();
}
inline long stol(const std::string& s, std::size_t* used = nullptr, int base = 10) {
    const auto ask_std = [&] { return std::stol(s, used, base); };
    return base == 10 ? detail::number_text::from_string<long>(s, used, ask_std) : ask_std();
}
inline long long stoll(const std::string& s, std::size_t* used = nullptr, int base = 10) {
    const auto ask_std = [&] { return std::stoll(s, used, base); };
    return base == 10 ? detail::number_text::from_string<long long>(s, used, ask_std) : ask_std();
}
inline unsigned long stoul(const std::string& s, std::size_t* used = nullptr, int base = 10) {
    const auto ask_std = [&] { return std::stoul(s, used, base); };
    return base == 10 ? detail::number_text::from_string<unsigned long>(s, used, ask_std) : ask_std();
}
inline unsigned long long stoull(const std::string& s, std::size_t* used = nullptr, int base = 10) {
    const auto ask_std = [&] { return std::stoull(s, used, base); };
    return base == 10 ? detail::number_text::from_string<unsigned long long>(s, used, ask_std) : ask_std();
}
inline float stof(const std::string& s, std::size_t* used = nullptr) {
    return detail::number_text::real_from_string<float>(s, used, [&] { return std::stof(s, used); });
}
inline double stod(const std::string& s, std::size_t* used = nullptr) {
    return detail::number_text::real_from_string<double>(s, used, [&] { return std::stod(s, used); });
}

inline int stoi(const std::wstring& s, std::size_t* used = nullptr, int base = 10) { return std::stoi(s, used, base); }
inline long stol(const std::wstring& s, std::size_t* used = nullptr, int base = 10) { return std::stol(s, used, base); }
inline long long stoll(const std::wstring& s, std::size_t* used = nullptr, int base = 10) { return std::stoll(s, used, base); }
inline unsigned long stoul(const std::wstring& s, std::size_t* used = nullptr, int base = 10) { return std::stoul(s, used, base); }
inline unsigned long long stoull(const std::wstring& s, std::size_t* used = nullptr, int base = 10) { return std::stoull(s, used, base); }
inline float stof(const std::wstring& s, std::size_t* used = nullptr) { return std::stof(s, used); }
inline double stod(const std::wstring& s, std::size_t* used = nullptr) { return std::stod(s, used); }

} // namespace vibes
