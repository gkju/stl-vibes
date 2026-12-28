#pragma once

#include <cstddef>
#include <cstring>
#include <new>
#include <type_traits>
#include <typeinfo>
#include <utility>

namespace vibes::detail {

// How to handle the type in a box. A null function means that the bytes of the
// box can simply be copied, or that there is nothing to destroy.
struct box_type {
    void (*copy)(void* to, const void* from);
    void (*move)(void* to, void* from) noexcept; // Also ends the lifetime of 'from'.
    void (*destroy)(void*) noexcept;
#ifdef __cpp_rtti
    const std::type_info* info;
#endif
};

// Storage for one value of any copyable type. Values of up to 32 bytes sit
// inside, larger ones on the heap.
class box {
public:
    static constexpr std::size_t room = 32;
    template<class T>
    static constexpr bool inside = sizeof(T) <= room && alignof(T) <= alignof(void*) && std::is_nothrow_move_constructible_v<T>;

    constexpr box() noexcept : empty_() {}
    box(const box& other) : box() {
        if (!other.type_) return;
        if (other.type_->copy) other.type_->copy(bytes_, other.bytes_);
        else std::memcpy(bytes_, other.bytes_, room);
        type_ = other.type_;
    }
    box(box&& other) noexcept : box() { take(other); }
    box& operator=(const box& other) { return *this = box(other); }
    box& operator=(box&& other) noexcept {
        box value(std::move(other)); // 'other' may be part of the value destroyed here.
        reset();
        take(value);
        return *this;
    }
    ~box() { destroy(); }

    template<class T, class... Args>
    T& emplace(Args&&... args) {
        reset();
        T* value;
        if constexpr (inside<T>) {
            value = ::new (static_cast<void*>(bytes_)) T(std::forward<Args>(args)...);
        } else {
            value = new T(std::forward<Args>(args)...);
            std::memcpy(bytes_, &value, sizeof value);
        }
        type_ = &type_of<T>;
        return *value;
    }
    void reset() noexcept {
        destroy();
        type_ = nullptr;
    }

    explicit operator bool() const noexcept { return type_; }
    const box_type* type() const noexcept { return type_; }
    void* bytes() const noexcept { return const_cast<unsigned char*>(bytes_); }

    // The value, if it is a T.
    template<class T>
    T* get() const noexcept {
        if (type_ == &type_of<T>) return at<T>(bytes());
#ifdef __cpp_rtti
        // Shared libraries may have a copy of type_of<T> each.
        if (type_ && *type_->info == typeid(T)) return at<T>(bytes());
#endif
        return nullptr;
    }
    // Where a box with these bytes keeps its T.
    template<class T>
    static T* at(void* bytes) noexcept {
        if constexpr (inside<T>) {
            return std::launder(static_cast<T*>(bytes));
        } else {
            T* value;
            std::memcpy(&value, bytes, sizeof value);
            return value;
        }
    }

private:
    void take(box& other) noexcept {
        type_ = other.type_;
        if (!type_) return;
        if (type_->move) type_->move(bytes_, other.bytes_);
        else std::memcpy(bytes_, other.bytes_, room);
        other.type_ = nullptr;
    }
    void destroy() noexcept {
        if (type_ && type_->destroy) type_->destroy(bytes_);
    }

    template<class T>
    static void copy_value(void* to, const void* from) {
        const T& value = *at<T>(const_cast<void*>(from));
        if constexpr (inside<T>) {
            ::new (to) T(value);
        } else {
            T* copy = new T(value);
            std::memcpy(to, &copy, sizeof copy);
        }
    }
    template<class T>
    static void move_value(void* to, void* from) noexcept {
        T* value = at<T>(from);
        ::new (to) T(std::move(*value));
        value->~T();
    }
    template<class T>
    static void destroy_value(void* bytes) noexcept {
        if constexpr (inside<T>) at<T>(bytes)->~T();
        else delete at<T>(bytes);
    }

    template<class T>
    static constexpr bool plain = inside<T> && std::is_trivially_copyable_v<T>;
    template<class T>
    static constexpr box_type type_of = {
        plain<T> ? nullptr : &copy_value<T>,
        plain<T> || !inside<T> ? nullptr : &move_value<T>,
        plain<T> ? nullptr : &destroy_value<T>,
#ifdef __cpp_rtti
        &typeid(T),
#endif
    };

    union {
        char empty_; // Lets a global empty box be initialised before the program starts.
        alignas(void*) unsigned char bytes_[room];
    };
    const box_type* type_ = nullptr;
};

} // namespace vibes::detail
