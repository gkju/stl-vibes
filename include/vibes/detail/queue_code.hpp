#pragma once

#include "narrow.hpp"
#include "sort_simd.hpp"

#include <array>
#include <bit>
#include <climits>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <tuple>
#include <type_traits>
#include <utility>

// Elements of a priority queue as unsigned numbers in the same order, so that vector
// instructions can compare them. The number holds the whole element, and turns back
// into exactly the same one. Numbers, pointers, and pairs, tuples and arrays of them
// have such a code if it fits into 128 bits.

#if (VIBES_SORT_AVX512 || (VIBES_NARROW == 32 && defined(__x86_64__))) && defined(__SIZEOF_INT128__)
#define VIBES_VECTOR_QUEUE 1
namespace vibes::detail::queue {

__extension__ using u128 = unsigned __int128;

// The code of an element of more than 64 bits, compared by its high half first.
struct wide {
    std::uint64_t high, low;
    u128 number() const { return static_cast<u128>(high) << 64 | low; }
    friend bool operator<(const wide& a, const wide& b) { return a.high < b.high || (a.high == b.high && a.low < b.low); }
    friend bool operator<=(const wide& a, const wide& b) { return !(b < a); }
};

// The same, but only the high half counts.
struct keyed : wide {
    friend bool operator<(const keyed& a, const keyed& b) { return a.high < b.high; }
    friend bool operator<=(const keyed& a, const keyed& b) { return a.high <= b.high; }
};

template<class B>
constexpr B low_ones(std::size_t n) { return n == 0 ? B{0} : static_cast<B>(static_cast<B>(~B{0}) >> (sizeof(B) * CHAR_BIT - n)); }

// How one value joins a code. 'rest' is the code of the values after it and has L bits.
// put returns both together. take returns the value and leaves the rest in 'code'.
template<class T> struct field { static constexpr std::size_t bits = 0; }; // It has no code.

template<class T> requires(std::integral<T> && !std::is_volatile_v<T> && sizeof(T) <= 8)
struct field<T> {
    static constexpr std::size_t bits = sizeof(T) * CHAR_BIT;
    using raw = std::conditional_t<sizeof(T) <= 4, std::uint32_t, std::uint64_t>;
    static constexpr raw flip = std::is_signed_v<T> ? raw{1} << (bits - 1) : raw{0};
    template<std::size_t L, bool Last, class B> static B put(T x, B rest) {
        return static_cast<B>(static_cast<B>((static_cast<raw>(x) ^ flip) & low_ones<raw>(bits)) << L) | rest;
    }
    template<std::size_t L, bool Last, class B> static T take(B& code) {
        const auto x = static_cast<raw>(static_cast<raw>(code >> L) ^ flip);
        code &= low_ones<B>(L);
        return static_cast<T>(x);
    }
};

template<class T>
struct field<T*> {
    static constexpr std::size_t bits = sizeof(T*) * CHAR_BIT;
    using number = field<std::uintptr_t>;
    template<std::size_t L, bool Last, class B> static B put(T* x, B rest) {
        return number::template put<L, Last>(reinterpret_cast<std::uintptr_t>(x), rest);
    }
    template<std::size_t L, bool Last, class B> static T* take(B& code) {
        return reinterpret_cast<T*>(number::template take<L, Last>(code));
    }
};

// Negative numbers have all bits inverted, others only the sign. So -0.0 and 0.0 get
// neighbouring codes. They are equal, and what follows them has to decide first: both
// share the range of the two codes, with the sign as the lowest bit.
template<class T> requires(std::same_as<T, float> || std::same_as<T, double>)
struct field<T> {
    static constexpr std::size_t bits = sizeof(T) * CHAR_BIT;
    using raw = std::conditional_t<sizeof(T) == 4, std::uint32_t, std::uint64_t>;
    using signed_raw = std::make_signed_t<raw>;
    static constexpr raw sign = raw{1} << (bits - 1), minus_zero = sign - 1;
    template<std::size_t L, bool Last, class B> static B put(T x, B rest) {
        const auto b = std::bit_cast<raw>(x);
        if constexpr (!Last) {
            if (static_cast<raw>(b << 1) == 0) [[unlikely]]
                return static_cast<B>(static_cast<B>(minus_zero) << L) + static_cast<B>(static_cast<B>(rest << 1) | B{b == 0});
        }
        return static_cast<B>(static_cast<B>(static_cast<raw>(b ^ (static_cast<raw>(static_cast<signed_raw>(b) >> (bits - 1)) | sign))) << L) | rest;
    }
    template<std::size_t L, bool Last, class B> static T take(B& code) {
        const auto c = static_cast<raw>(code >> L);
        if constexpr (!Last) {
            if (static_cast<raw>(c - minus_zero) <= 1) [[unlikely]] {
                const B both = code - static_cast<B>(static_cast<B>(minus_zero) << L);
                code = both >> 1;
                return both & 1 ? T(0) : -T(0);
            }
        }
        code &= low_ones<B>(L);
        return std::bit_cast<T>(static_cast<raw>(c ^ (static_cast<raw>(static_cast<signed_raw>(static_cast<raw>(~c)) >> (bits - 1)) | sign)));
    }
};

// Several values, the first one in the highest bits.
template<class T, class... Part>
struct fields {
    static constexpr std::size_t bits = ((field<Part>::bits != 0) && ...) ? (field<Part>::bits + ...) : 0;
    template<std::size_t I> using part = field<std::tuple_element_t<I, std::tuple<Part...>>>;
    // The bits of the values from the one with index I on.
    template<std::size_t I> static constexpr std::size_t from() {
        if constexpr (I == sizeof...(Part)) return 0;
        else return part<I>::bits + from<I + 1>();
    }
    template<std::size_t L, bool Last, std::size_t I = 0, class B> static B put(const T& x, B rest) {
        if constexpr (I == sizeof...(Part)) return rest;
        else return part<I>::template put<L + from<I + 1>(), Last && I + 1 == sizeof...(Part)>(std::get<I>(x), put<L, Last, I + 1>(x, rest));
    }
    template<std::size_t L, bool Last, class B> static T take(B& code) {
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            // Braces keep the calls in order.
            return T{part<I>::template take<L + from<I + 1>(), Last && I + 1 == sizeof...(Part)>(code)...};
        }(std::index_sequence_for<Part...>{});
    }
};
template<class A, class B>
struct field<std::pair<A, B>> : fields<std::pair<A, B>, A, B> {};
template<class... Part> requires(sizeof...(Part) > 0)
struct field<std::tuple<Part...>> : fields<std::tuple<Part...>, Part...> {};
template<class T, std::size_t N> requires(N > 0 && N <= 16)
struct field<std::array<T, N>> {
    static constexpr std::size_t bits = N * field<T>::bits;
    template<std::size_t L, bool Last, class B> static B put(const std::array<T, N>& x, B rest) { return put_from<L, Last, 0>(x, rest); }
    template<std::size_t L, bool Last, std::size_t I, class B> static B put_from(const std::array<T, N>& x, B rest) {
        if constexpr (I == N) return rest;
        else return field<T>::template put<L + (N - 1 - I) * field<T>::bits, Last && I + 1 == N>(x[I], put_from<L, Last, I + 1>(x, rest));
    }
    template<std::size_t L, bool Last, class B> static std::array<T, N> take(B& code) {
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            return std::array<T, N>{field<T>::template take<L + (N - 1 - I) * field<T>::bits, Last && I + 1 == N>(code)...};
        }(std::make_index_sequence<N>{});
    }
};

template<class C, class T>
inline constexpr bool pops_largest = std::same_as<C, std::less<>> || std::same_as<C, std::less<T>> || std::same_as<C, std::ranges::less>;
template<class C, class T>
inline constexpr bool pops_smallest = std::same_as<C, std::greater<>> || std::same_as<C, std::greater<T>> || std::same_as<C, std::ranges::greater>;

// A pair, tuple or array with a pointer to the user's type in it can have an operator of the
// user's, which std::less finds and which wins against the one of the library. The calls below
// are ambiguous then. Only an operator that is a template itself isn't noticed.
template<class T>
struct like : T {
    friend void operator<(const T&, const T&) {}
    friend void operator>(const T&, const T&) {}
    friend void operator<=>(const T&, const T&) {}
};
template<class T> inline constexpr bool ordered_by_library = true;
template<class T, class... Part>
inline constexpr bool parts_ordered_by_library = requires(const like<T>& x) { x < x; x > x; x <=> x; } && (ordered_by_library<Part> && ...);
template<class A, class B> inline constexpr bool ordered_by_library<std::pair<A, B>> = parts_ordered_by_library<std::pair<A, B>, A, B>;
template<class... Part> inline constexpr bool ordered_by_library<std::tuple<Part...>> = parts_ordered_by_library<std::tuple<Part...>, Part...>;
template<class T, std::size_t N> inline constexpr bool ordered_by_library<std::array<T, N>> = parts_ordered_by_library<std::array<T, N>, T>;
// They may also have specialised std::less for a pointer to it.
template<class T, class C> inline constexpr bool may_be_specialised = false;
template<class T, class C> requires(std::same_as<C, std::less<T*>> || std::same_as<C, std::greater<T*>>)
inline constexpr bool may_be_specialised<T*, C> = std::is_class_v<T> || std::is_union_v<T> || std::is_enum_v<T>;

template<class T, class C>
concept has_code = field<T>::bits > 0 && field<T>::bits <= 128 && std::is_trivially_destructible_v<T> &&
                   std::is_default_constructible_v<T> && std::is_copy_assignable_v<T> && (pops_largest<C, T> || pops_smallest<C, T>) &&
                   ordered_by_library<T> && !may_be_specialised<T, C>;

// The element that pops first has the smallest code.
template<class T, class C>
struct coder {
    static constexpr std::size_t used = field<T>::bits;
    using number = std::conditional_t<used <= 32, std::uint32_t, std::conditional_t<used <= 64, std::uint64_t, u128>>;
    using code = std::conditional_t<std::same_as<number, u128>, wide, number>;
    static constexpr number flip = pops_largest<C, T> ? static_cast<number>(~number{0}) : number{0};
    // Unused bits of a wide code are the lowest ones, so that its first 64 bits often are one value.
    static constexpr std::size_t unused = std::same_as<code, wide> ? 128 - used : 0;

    static code to(const T& x) {
        const auto n = static_cast<number>(field<T>::template put<unused, true>(x, number{0}) ^ flip);
        if constexpr (std::same_as<code, wide>) return {static_cast<std::uint64_t>(n >> 64), static_cast<std::uint64_t>(n)};
        else return n;
    }
    static T from(const code& c) {
        number n;
        if constexpr (std::same_as<code, wide>) n = static_cast<number>(static_cast<number>(c.high) << 64 | c.low);
        else n = c;
        n = static_cast<number>(n ^ flip);
        return field<T>::template take<unused, true>(n);
    }
};

} // namespace vibes::detail::queue
#else
#define VIBES_VECTOR_QUEUE 0
#endif
