#pragma once

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <stdexcept>
#include <type_traits>
#include <utility>

// Node handles for the compliant containers.
//
// Elements normally share blocks of memory. That is most of why the containers are small
// and fast, but an element in such a block can't leave its container and take its memory
// along, as extract(), merge() and insert(node_type&&) need. So a program that calls one of
// them for some element type gets containers of that type that allocate each element by
// itself, as std does. Nobody else pays: the compiler sees the calls when it instantiates
// them, and a flag is set before the first ordinary global object is made.
namespace vibes::detail::nodes {

// Libraries share the flags below even if they hide their other symbols.
#if defined(__GNUC__)
#define VIBES_SHARED [[gnu::visibility("default")]]
#else
#define VIBES_SHARED
#endif

// Which element types need memory of their own in this program.
template<class Element>
struct VIBES_SHARED alone {
    static inline bool wanted = false;
    struct request {
        request() noexcept { wanted = true; }
        void make() const noexcept {}
    };
#if defined(__GNUC__) && defined(__ELF__)
    [[gnu::init_priority(101)]]
#endif
    static inline request requested{};
};
// Instantiating this is what counts, not calling it.
template<class Element>
void want() noexcept { alone<Element>::requested.make(); }

// Only possible if a plugin was loaded at run time, or a library hides its symbols, and only
// one side uses nodes. Moving the element instead would break pointers without a word.
[[noreturn]] inline void refuse() {
    constexpr const char* why = "vibes: extract() or merge() on a container made by a library that was built without them";
#if defined(__cpp_exceptions)
    throw std::logic_error(why);
#else
    std::fputs(why, stderr);
    std::abort();
#endif
}

// What extract() returns. Store says what is in it: how to find the value, and how to free it.
template<class Store, class Key, class Mapped, class Allocator>
class handle;

template<class Store, class Key, class Mapped>
struct contents {
    using key_type = Key;
    using mapped_type = Mapped;
    key_type& key() const { return const_cast<Key&>(Store::value(place_).first); }
    mapped_type& mapped() const { return Store::value(place_).second; }

protected:
    void* place_ = nullptr;
};
template<class Store, class Key>
struct contents<Store, Key, void> {
    using value_type = Key;
    value_type& value() const { return Store::value(place_); }

protected:
    void* place_ = nullptr;
};

template<class Store, class Key, class Mapped, class Allocator>
class handle : public contents<Store, Key, Mapped> {
    using base = contents<Store, Key, Mapped>;
    using traits = std::allocator_traits<Allocator>;

public:
    using allocator_type = Allocator;

    constexpr handle() noexcept = default;
    handle(handle&& o) noexcept : base(o), alloc_(std::move(o.alloc_)) { o.forget(); }
    handle& operator=(handle&& o) noexcept(traits::propagate_on_container_move_assignment::value || traits::is_always_equal::value) {
        destroy(); // Moving a handle to itself empties it.
        this->place_ = o.place_;
        if (!alloc_) {
            if (o.alloc_) alloc_.emplace(std::move(*o.alloc_));
        } else if constexpr (traits::propagate_on_container_move_assignment::value) {
            if (o.alloc_) alloc_ = std::move(o.alloc_);
        }
        if (!this->place_) alloc_.reset();
        o.forget();
        return *this;
    }
    ~handle() { destroy(); }

    allocator_type get_allocator() const { return *alloc_; }
    explicit operator bool() const noexcept { return this->place_; }
    [[nodiscard]] bool empty() const noexcept { return !this->place_; }

    void swap(handle& o) noexcept(traits::propagate_on_container_swap::value || traits::is_always_equal::value) {
        using std::swap;
        swap(this->place_, o.place_);
        if (alloc_ && o.alloc_) {
            if constexpr (traits::propagate_on_container_swap::value) swap(*alloc_, *o.alloc_);
        } else if (alloc_) hand_over(alloc_, o.alloc_); // Some allocators can't be assigned to, or swapped.
        else if (o.alloc_) hand_over(o.alloc_, alloc_);
    }
    friend void swap(handle& a, handle& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    friend Store;

    handle(void* place, const Allocator& alloc) : alloc_(alloc) { this->place_ = place; }
    void forget() noexcept {
        this->place_ = nullptr;
        alloc_.reset();
    }
    void destroy() noexcept {
        if (!this->place_) return;
        traits::destroy(*alloc_, std::addressof(Store::value(this->place_)));
        Store::free(*alloc_, this->place_);
        forget();
    }

    static void hand_over(std::optional<Allocator>& from, std::optional<Allocator>& to) noexcept {
        to.emplace(std::move(*from));
        from.reset();
    }

    std::optional<Allocator> alloc_;
};

template<class Iterator, class Handle>
struct insert_result {
    Iterator position{};
    bool inserted = false;
    Handle node{};
};

} // namespace vibes::detail::nodes
