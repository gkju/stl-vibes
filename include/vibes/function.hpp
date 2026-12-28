#pragma once

#include "detail/box.hpp"

#include <concepts>
#include <cstddef>
#include <functional>
#include <type_traits>
#include <utility>

namespace vibes {

using std::bad_function_call;

template<class> class function;

namespace detail {
// Callables that can be empty, and then give an empty function.
template<class F>
constexpr bool may_be_empty = std::is_pointer_v<F> || std::is_member_pointer_v<F>;
template<class S> constexpr bool may_be_empty<std::function<S>> = true;
template<class S> constexpr bool may_be_empty<vibes::function<S>> = true;
} // namespace detail

namespace detail {
// In this order, as asking whether a type can be copied may ask this question again.
template<class F, class Self, class R, class... Args>
concept callable_for = !std::same_as<std::remove_cvref_t<F>, Self> &&
    std::is_invocable_r_v<R, std::decay_t<F>&, Args...> && std::is_copy_constructible_v<std::decay_t<F>>;
} // namespace detail

// std::function with room for 32 bytes, so that a lambda that captures up to four
// pointers, or a shared_ptr, needs no heap memory. GCC's std::function has room for 16
// bytes and only for what can be copied byte by byte. Takes 48 bytes instead of 32.
template<class R, class... Args>
class function<R(Args...)> {
    // Small arguments travel in registers, others by reference.
    template<class A>
    using passed = std::conditional_t<std::is_scalar_v<A>, A, A&&>;
public:
    using result_type = R;

    function() noexcept {}
    function(std::nullptr_t) noexcept {}
    function(const function&) = default;
    function(function&&) noexcept = default;
    function& operator=(const function&) = default;
    function& operator=(function&&) noexcept = default;

    template<class F> requires detail::callable_for<F, function, R, Args...>
    function(F&& f) {
        using D = std::decay_t<F>;
        if constexpr (detail::may_be_empty<D> && !std::is_function_v<std::remove_reference_t<F>>) if (!f) return;
        value_.emplace<D>(std::forward<F>(f));
        call_ = &call<D>;
    }

    function& operator=(std::nullptr_t) noexcept {
        value_.reset();
        return *this;
    }
    template<class F> requires detail::callable_for<F, function, R, Args...>
    function& operator=(F&& f) { return *this = function(std::forward<F>(f)); }
    template<class F>
    function& operator=(std::reference_wrapper<F> f) noexcept { return *this = function(f); }

    R operator()(Args... args) const {
        if (!value_) [[unlikely]] throw bad_function_call();
        return call_(value_.bytes(), std::forward<Args>(args)...);
    }

    explicit operator bool() const noexcept { return static_cast<bool>(value_); }
    void swap(function& other) noexcept { std::swap(*this, other); }

#ifdef __cpp_rtti
    const std::type_info& target_type() const noexcept { return value_ ? *value_.type()->info : typeid(void); }
#endif
    template<class T>
    T* target() noexcept { return find_target<T>(); }
    template<class T>
    const T* target() const noexcept { return find_target<T>(); }

private:
    template<class T>
    T* find_target() const noexcept {
        if constexpr (std::is_copy_constructible_v<T> && std::is_object_v<T>)
            return value_.template get<std::remove_const_t<T>>();
        else return nullptr;
    }
    template<class D>
    static R call(void* bytes, passed<Args>... args) {
        D& f = *detail::box::at<D>(bytes);
        if constexpr (std::is_void_v<R>) std::invoke(f, std::forward<Args>(args)...);
        else return std::invoke(f, std::forward<Args>(args)...);
    }

    detail::box value_;
    R (*call_)(void*, passed<Args>...) = nullptr;
};

template<class S>
void swap(function<S>& a, function<S>& b) noexcept { a.swap(b); }
template<class S>
bool operator==(const function<S>& f, std::nullptr_t) noexcept { return !f; }

namespace detail {
template<class> struct signature;
template<class S> struct signature<std::function<S>> { using type = S; };
} // namespace detail

// The signatures std::function finds.
template<class F>
function(F) -> function<typename detail::signature<decltype(std::function(std::declval<F>()))>::type>;

} // namespace vibes
