#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

// Node handles for the compliant containers.
//
// Elements normally share blocks of memory. That is most of why the containers are small
// and fast, but an element in such a block can't leave its container and take its memory
// along, as extract(), merge() and insert(node_type&&) need. So a program that calls one of
// them for some element type gets containers of that type that allocate each element by
// itself, as std does. Nobody else pays: the compiler sees the calls when it instantiates
// them, and the linker tells the others, see sign.
//
// Without ELF there is only a flag, which is set too late for global containers that are filled
// before it, and plugins loaded at run time come too late for all containers that are in use. The linker
// also misses a library that uses node handles if the program is only linked to another one that needs it.
// A program that has these can define VIBES_NODE_HANDLES as 1 for all its files. Then every container
// allocates each element by itself. Otherwise extract() and merge() throw there.
// That also goes for a library linked with -Bsymbolic, which has flags of its own. -Bsymbolic-functions is fine.
namespace vibes::detail::nodes {

// Libraries share the flags below even if they hide their other symbols, unless they hide the
// type of the elements too.
#if defined(__GNUC__)
#define VIBES_SHARED [[gnu::visibility("default")]]
#else
#define VIBES_SHARED
#endif

#if !defined(VIBES_NODE_SIGNS) // Our tests set it to 0, to see with ELF what happens without.
#if defined(__GNUC__) && defined(__ELF__)
#define VIBES_NODE_SIGNS 1
#else
#define VIBES_NODE_SIGNS 0
#endif
#endif
#if VIBES_NODE_SIGNS
#define VIBES_FIRST [[gnu::init_priority(101)]]
#else
#define VIBES_FIRST
#endif
#if defined(VIBES_NODE_HANDLES) && VIBES_NODE_HANDLES
inline constexpr bool always = true;
#else
inline constexpr bool always = false;
#endif

// Whether node handles are used with an element type. Tells the iterators of the ordered
// containers whether merge() can have moved an element. Never changes after the start.
template<class Element>
struct VIBES_SHARED alone { static inline bool wanted = always; };

// Containers with memory for each element work differently in places. Those functions are in a struct
// that Kind::code() returns, and only a program that needs them has them. Kind names the types that
// they depend on, and element. The flag says whose code it is.
struct VIBES_SHARED found { const bool* flag; const void* code; };

// A function node_handles(sign<name>) exists only if some file of the program, or of a library
// linked to it, uses node handles with the Kind of that name. The others see a weak symbol without
// a definition, whose address is null. That is settled before any code runs, also that of libraries,
// which start before the program.
// It is the name and not the type, because a type from an unnamed namespace would make the symbol
// local to the file, and the linker would miss it. Two types can share a name, so the function also
// says whose flag it means. GCC and Clang write some names differently, such as unsigned long.
// Between a program and a library from two compilers those are found only after the start.
template<std::uint64_t Name>
struct VIBES_SHARED sign {};
template<class Kind>
consteval std::uint64_t name_of() {
#if VIBES_NODE_SIGNS
    std::string_view name = __PRETTY_FUNCTION__; // "... [with Kind = the name; ...]", or without "with".
    name.remove_prefix(name.find("Kind = "));
    name = name.substr(0, std::min(name.find(';'), name.rfind(']')));
    std::uint64_t hash = 0xcbf29ce484222325;
    for (std::size_t i = 0; i < name.size(); ++i) {
        if (name[i] == ' ') continue;
        if (name.substr(i).starts_with("__cxx11::")) i += 9;
        hash = (hash ^ static_cast<unsigned char>(name[i])) * 0x100000001b3;
    }
    return hash;
#else
    return 0;
#endif
}
template<std::uint64_t Name>
constexpr auto weak_sign() noexcept {
#if VIBES_NODE_SIGNS
    extern found node_handles(sign<Name>) noexcept __attribute__((weak, visibility("default")));
    return &node_handles;
#else
    return static_cast<found (*)(sign<Name>) noexcept>(nullptr);
#endif
}
template<class Kind>
struct signed_by;

// The function, or null as long as nobody uses node handles.
template<class Kind>
struct VIBES_SHARED linked {
    using finder = found (*)(sign<name_of<Kind>()>) noexcept;
    static constinit inline finder find = weak_sign<name_of<Kind>()>();
};
// Only want() may name this. It isn't a member of linked, which every container uses, because MSVC makes the static
// inline objects of a class template as soon as the class is used. Its linker drops those that nothing refers to,
// but not if a type is from an unnamed namespace. Such containers would then pay without using node handles.
template<class Kind>
struct VIBES_SHARED requested {
    struct request {
        request() noexcept;
#if VIBES_NODE_SIGNS
        void make() const noexcept {}
#else
        // Microsoft's linker drops an object of a template together with its constructor if no code is left that
        // refers to it. So this has to read something.
        void make() const noexcept { [[maybe_unused]] const char seen = const_cast<const volatile char&>(here); }
        char here = 1;
#endif
    };
    VIBES_FIRST static inline request now{};
};
#if VIBES_NODE_SIGNS
template<class Kind>
struct signed_by {
    [[gnu::visibility("default")]] friend found node_handles(sign<name_of<Kind>()>) noexcept {
        return {&alone<typename Kind::element>::wanted, Kind::code()};
    }
};
#endif
template<class Kind>
requested<Kind>::request::request() noexcept {
#if VIBES_NODE_SIGNS
    auto f = weak_sign<name_of<Kind>()>(); // Declared before it is defined, or Clang ignores that it is visible.
    (void)sizeof(signed_by<Kind>);
    __asm__("" : "+r"(f)); // So the function is really there.
#else
    const typename linked<Kind>::finder f = [](sign<name_of<Kind>()>) noexcept { return found{&alone<typename Kind::element>::wanted, Kind::code()}; };
#endif
    linked<Kind>::find = f;
    alone<typename Kind::element>::wanted = true;
}
// Instantiating this is what counts, not calling it.
template<class Kind>
void want() noexcept { requested<Kind>::now.make(); }

template<class Kind>
#if defined(__GNUC__)
[[gnu::noinline, gnu::cold]]
#endif
const void* ask() noexcept {
    const found f = linked<Kind>::find({});
    // If libraries hide the flags from each other, iterators couldn't tell that merge() moved an element.
    return f.flag == &alone<typename Kind::element>::wanted ? f.code : nullptr;
}
// For a container that gets its first memory: what Kind::code() returns if it needs memory for
// each element, or else null.
template<class Kind>
const void* wanted_code() noexcept {
    if constexpr (always) return Kind::code();
    else {
        auto f = linked<Kind>::find;
#if VIBES_NODE_SIGNS
        __asm__("" : "+r"(f)); // Without this GCC can think that a weak function is never null.
#endif
        if (f) [[unlikely]] return ask<Kind>();
        return nullptr;
    }
}

// Only for the cases above, or if a library hides its symbols and only one side uses nodes.
// Moving the element instead would break pointers without a word.
[[noreturn]] inline void refuse() {
    constexpr const char* why = "vibes: extract() or merge() on a container that was filled before the program was known to use them. "
                                "Build all of it with -DVIBES_NODE_HANDLES=1";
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
