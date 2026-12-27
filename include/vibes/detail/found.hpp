// What a search returns when the container has no iterators.
#pragma once

#include <cassert>
#include <cstddef>
#include <memory>
#include <type_traits>

namespace vibes {

// Refers to one element, or to none. It can be tested, compared and followed
// like a pointer, but there is no ++, + or []: the elements next to it in memory
// need not be the next ones in order, and may not exist. Any change to the
// container ends it.
template<class T>
class found {
public:
    using element_type = T;

    constexpr found() noexcept = default;
    constexpr found(std::nullptr_t) noexcept {}
    constexpr explicit found(T& element) noexcept : at_(std::addressof(element)) {}
    constexpr operator found<const T>() const noexcept requires(!std::is_const_v<T>) { return at_ ? found<const T>(*at_) : found<const T>(); }

    constexpr explicit operator bool() const noexcept { return at_ != nullptr; }
    constexpr T& operator*() const noexcept { assert(at_); return *at_; }
    constexpr T* operator->() const noexcept { assert(at_); return at_; }

    friend constexpr bool operator==(found, found) noexcept = default;
    friend constexpr bool operator==(found a, std::nullptr_t) noexcept { return !a.at_; }

private:
    T* at_ = nullptr;
};

} // namespace vibes
