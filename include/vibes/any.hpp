#pragma once

#include "detail/box.hpp"

#include <any>
#include <initializer_list>
#include <utility>

namespace vibes {

using std::bad_any_cast;

namespace detail {
template<class T> constexpr bool is_type_tag = false;
template<class T> constexpr bool is_type_tag<std::in_place_type_t<T>> = true;
}

class any;
template<class T> const T* any_cast(const any*) noexcept;
template<class T> T* any_cast(any*) noexcept;

// std::any with room for 32 bytes, so that a std::string, a vector or a small struct
// needs no heap memory of its own. It takes 40 bytes; std's takes 16 with GCC and 32 with libc++.
class any {
public:
    constexpr any() noexcept {}
    any(const any&) = default;
    any(any&&) noexcept = default;
    any& operator=(const any&) = default;
    any& operator=(any&&) noexcept = default;

    template<class V, class T = std::decay_t<V>>
        requires (!std::is_same_v<T, any> && !detail::is_type_tag<T> && std::is_copy_constructible_v<T>)
    any(V&& value) { value_.emplace<T>(std::forward<V>(value)); }
    template<class V, class... Args, class T = std::decay_t<V>>
        requires (std::is_copy_constructible_v<T> && std::is_constructible_v<T, Args...>)
    explicit any(std::in_place_type_t<V>, Args&&... args) { value_.emplace<T>(std::forward<Args>(args)...); }
    template<class V, class U, class... Args, class T = std::decay_t<V>>
        requires (std::is_copy_constructible_v<T> && std::is_constructible_v<T, std::initializer_list<U>&, Args...>)
    explicit any(std::in_place_type_t<V>, std::initializer_list<U> list, Args&&... args) {
        value_.emplace<T>(list, std::forward<Args>(args)...);
    }

    template<class V, class T = std::decay_t<V>>
        requires (!std::is_same_v<T, any> && std::is_copy_constructible_v<T>)
    any& operator=(V&& value) { return *this = any(std::forward<V>(value)); }

    template<class V, class... Args, class T = std::decay_t<V>>
        requires (std::is_copy_constructible_v<T> && std::is_constructible_v<T, Args...>)
    T& emplace(Args&&... args) { return value_.emplace<T>(std::forward<Args>(args)...); }
    template<class V, class U, class... Args, class T = std::decay_t<V>>
        requires (std::is_copy_constructible_v<T> && std::is_constructible_v<T, std::initializer_list<U>&, Args...>)
    T& emplace(std::initializer_list<U> list, Args&&... args) { return value_.emplace<T>(list, std::forward<Args>(args)...); }

    void reset() noexcept { value_.reset(); }
    void swap(any& other) noexcept { std::swap(value_, other.value_); }
    bool has_value() const noexcept { return static_cast<bool>(value_); }
#ifdef __cpp_rtti
    const std::type_info& type() const noexcept { return value_ ? *value_.type()->info : typeid(void); }
#endif

private:
    template<class T> friend const T* any_cast(const any*) noexcept;
    template<class T> friend T* any_cast(any*) noexcept;
    detail::box value_;
};

inline void swap(any& a, any& b) noexcept { a.swap(b); }

template<class T, class... Args>
any make_any(Args&&... args) { return any(std::in_place_type<T>, std::forward<Args>(args)...); }
template<class T, class U, class... Args>
any make_any(std::initializer_list<U> list, Args&&... args) { return any(std::in_place_type<T>, list, std::forward<Args>(args)...); }

template<class T>
T* any_cast(any* a) noexcept {
    static_assert(!std::is_void_v<T>);
    if constexpr (std::is_same_v<std::decay_t<T>, std::remove_cv_t<T>> && std::is_copy_constructible_v<std::remove_cv_t<T>>)
        if (a) return a->value_.template get<std::remove_cv_t<T>>();
    return nullptr;
}
template<class T>
const T* any_cast(const any* a) noexcept { return vibes::any_cast<T>(const_cast<any*>(a)); }

template<class T>
T any_cast(const any& a) {
    using V = std::remove_cvref_t<T>;
    static_assert(std::is_constructible_v<T, const V&>);
    if (const V* value = vibes::any_cast<V>(&a)) return static_cast<T>(*value);
    throw bad_any_cast();
}
template<class T>
T any_cast(any& a) {
    using V = std::remove_cvref_t<T>;
    static_assert(std::is_constructible_v<T, V&>);
    if (V* value = vibes::any_cast<V>(&a)) return static_cast<T>(*value);
    throw bad_any_cast();
}
template<class T>
T any_cast(any&& a) {
    using V = std::remove_cvref_t<T>;
    static_assert(std::is_constructible_v<T, V>);
    if (V* value = vibes::any_cast<V>(&a)) return static_cast<T>(std::move(*value));
    throw bad_any_cast();
}

} // namespace vibes
