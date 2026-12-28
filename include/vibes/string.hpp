#pragma once

#include "detail/text.hpp"

#include <functional>
#include <initializer_list>
#include <memory_resource>
#include <ranges>
#include <string>
#include <string_view>
#include <utility>
#if __has_include(<format>)
#include <format>
#endif

namespace vibes {

// A std::basic_string or std::basic_string_view with quicker searches. It has the same
// size, converts both ways and can be passed wherever Base is expected. Code that
// receives it as Base uses Base's own searches. Only one-byte characters with
// the standard traits gain anything.
template<class Base>
class with_search : public Base {
    using C = typename Base::value_type;
    using view = std::basic_string_view<C, typename Base::traits_type>;
    static constexpr bool owns = !std::same_as<Base, view>;
    static constexpr bool quick = sizeof(C) == 1 && std::is_same_v<typename Base::traits_type, std::char_traits<C>>;

    template<class S>
    static constexpr bool other_text = !std::is_base_of_v<Base, S> && std::is_convertible_v<const S&, Base> &&
                                       !std::is_convertible_v<const S&, const C*>;
public:
    using typename Base::size_type;
    using Base::npos;

    using Base::Base;
    constexpr with_search() = default;
    constexpr with_search(const Base& text) : Base(text) {}
    constexpr with_search(Base&& text) noexcept : Base(std::move(text)) {}
    // Lets a function that takes our view accept our string, as std's view does with std's string.
    template<class S> requires (!owns && other_text<S>)
    constexpr with_search(const S& text) : Base(text) {}

    template<class T> requires (!std::is_base_of_v<with_search, std::remove_cvref_t<T>> && std::is_assignable_v<Base&, T>)
    constexpr with_search& operator=(T&& text) {
        Base::operator=(std::forward<T>(text));
        return *this;
    }
    constexpr with_search& operator=(std::initializer_list<C> text) requires owns {
        Base::operator=(text);
        return *this;
    }

    constexpr with_search substr(size_type pos = 0, size_type n = npos) const { return Base::substr(pos, n); }

    constexpr size_type find(view what, size_type pos = 0) const noexcept {
        if constexpr (quick) if (!std::is_constant_evaluated()) {
            if (pos > this->size()) return npos;
            const auto at = detail::text::find(this->data() + pos, this->size() - pos, what.data(), what.size());
            return at == npos ? npos : pos + at;
        }
        return Base::find(what, pos);
    }
    constexpr size_type find(C c, size_type pos = 0) const noexcept { return Base::find(c, pos); }
    constexpr size_type find(const C* what, size_type pos, size_type n) const { return find(view(what, n), pos); }

    constexpr size_type rfind(view what, size_type pos = npos) const noexcept {
        if constexpr (quick) if (!std::is_constant_evaluated())
            return detail::text::rfind(this->data(), this->size(), what.data(), what.size(), pos);
        return Base::rfind(what, pos);
    }
    constexpr size_type rfind(C c, size_type pos = npos) const noexcept { return find_last_of(view(&c, 1), pos); }
    constexpr size_type rfind(const C* what, size_type pos, size_type n) const { return rfind(view(what, n), pos); }

    constexpr size_type find_first_of(view set, size_type pos = 0) const noexcept {
        if constexpr (quick) if (!std::is_constant_evaluated()) return forwards<false>(set, pos);
        return Base::find_first_of(set, pos);
    }
    constexpr size_type find_first_of(C c, size_type pos = 0) const noexcept { return Base::find(c, pos); }
    constexpr size_type find_first_of(const C* set, size_type pos, size_type n) const { return find_first_of(view(set, n), pos); }

    constexpr size_type find_first_not_of(view set, size_type pos = 0) const noexcept {
        if constexpr (quick) if (!std::is_constant_evaluated()) return forwards<true>(set, pos);
        return Base::find_first_not_of(set, pos);
    }
    constexpr size_type find_first_not_of(C c, size_type pos = 0) const noexcept { return find_first_not_of(view(&c, 1), pos); }
    constexpr size_type find_first_not_of(const C* set, size_type pos, size_type n) const { return find_first_not_of(view(set, n), pos); }

    constexpr size_type find_last_of(view set, size_type pos = npos) const noexcept {
        if constexpr (quick) if (!std::is_constant_evaluated()) return backwards<false>(set, pos);
        return Base::find_last_of(set, pos);
    }
    constexpr size_type find_last_of(C c, size_type pos = npos) const noexcept { return rfind(c, pos); }
    constexpr size_type find_last_of(const C* set, size_type pos, size_type n) const { return find_last_of(view(set, n), pos); }

    constexpr size_type find_last_not_of(view set, size_type pos = npos) const noexcept {
        if constexpr (quick) if (!std::is_constant_evaluated()) return backwards<true>(set, pos);
        return Base::find_last_not_of(set, pos);
    }
    constexpr size_type find_last_not_of(C c, size_type pos = npos) const noexcept { return find_last_not_of(view(&c, 1), pos); }
    constexpr size_type find_last_not_of(const C* set, size_type pos, size_type n) const { return find_last_not_of(view(set, n), pos); }

#if __cplusplus > 202002L
    constexpr bool contains(view what) const noexcept { return find(what) != npos; }
    constexpr bool contains(C c) const noexcept { return find(c) != npos; }
#endif

private:
    template<bool Not>
    size_type forwards(view set, size_type pos) const {
        if (pos >= this->size()) return npos;
        const auto at = detail::text::find_of<false, Not>(this->data() + pos, this->size() - pos, set.data(), set.size());
        return at == npos ? npos : pos + at;
    }
    template<bool Not>
    size_type backwards(view set, size_type pos) const {
        const auto n = pos < this->size() ? pos + 1 : this->size();
        return detail::text::find_of<true, Not>(this->data(), n, set.data(), set.size());
    }
};

template<class C, class Traits = std::char_traits<C>, class Allocator = std::allocator<C>>
using basic_string = with_search<std::basic_string<C, Traits, Allocator>>;
template<class C, class Traits = std::char_traits<C>>
using basic_string_view = with_search<std::basic_string_view<C, Traits>>;

using string = basic_string<char>;
using wstring = basic_string<wchar_t>;
using u8string = basic_string<char8_t>;
using u16string = basic_string<char16_t>;
using u32string = basic_string<char32_t>;
using string_view = basic_string_view<char>;
using wstring_view = basic_string_view<wchar_t>;
using u8string_view = basic_string_view<char8_t>;
using u16string_view = basic_string_view<char16_t>;
using u32string_view = basic_string_view<char32_t>;

namespace pmr {
template<class C, class Traits = std::char_traits<C>>
using basic_string = vibes::basic_string<C, Traits, std::pmr::polymorphic_allocator<C>>;
using string = basic_string<char>;
}

} // namespace vibes

template<class Base>
struct std::hash<vibes::with_search<Base>> : std::hash<Base> {};
template<class C, class Traits>
inline constexpr bool std::ranges::enable_view<vibes::with_search<std::basic_string_view<C, Traits>>> = true;
template<class C, class Traits>
inline constexpr bool std::ranges::enable_borrowed_range<vibes::with_search<std::basic_string_view<C, Traits>>> = true;
#ifdef __cpp_lib_format
template<class Base, class C>
struct std::formatter<vibes::with_search<Base>, C> : std::formatter<Base, C> {};
#endif
