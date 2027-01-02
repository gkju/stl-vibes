#pragma once

#include "detail/failure.hpp"
#include "detail/follower.hpp"
#include "detail/guides.hpp"
#include "detail/hash_table.hpp"
#include "detail/nodes.hpp"
#include "detail/quiet.hpp"

#include <algorithm>
#include <concepts>
#include <functional>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory_resource>
#include <span>
#include <stdexcept>
#include <tuple>

namespace vibes {
namespace detail::hashing {

// ------------------------------------------------------------------- arena

template<bool> struct VIBES_SHARED saved_hash { std::uint64_t hash; };
template<> struct VIBES_SHARED saved_hash<false> {};

template<class Value, bool SavesHash, class Allocator>
struct VIBES_SHARED element : saved_hash<SavesHash> { // Shared, or the flags for it aren't either.
    // Whether code of the user's may run while an element is made or destroyed. It can use
    // the container, so everything has to be in order by then.
    static constexpr bool busy = !(std_allocator<Allocator> && quiet<Value>);
    static constexpr std::size_t offset = SavesHash ? std::max(sizeof(std::uint64_t), alignof(Value)) : 0; // Of the value.
    union { Value value; };
    element() noexcept {}
    ~element() {}
};

// Where an element is, and its place in its block, which gives the address of
// the block without reading the element. The place fits in the top 6 bits of the
// pointer on x86-64, where user addresses have at most 57 bits.
template<class Element>
class located {
#if defined(__x86_64__) && !defined(__SANITIZE_HWADDRESS__)
    static constexpr int low = 58;
    std::uint64_t bits_ = 0;

public:
    located() = default;
    located(Element* e, std::size_t place) noexcept : bits_(reinterpret_cast<std::uintptr_t>(e) | std::uint64_t{place} << low) {}
    Element* get() const noexcept { return reinterpret_cast<Element*>(bits_ & ((std::uint64_t{1} << low) - 1)); }
    std::size_t place() const noexcept { return static_cast<std::size_t>(bits_ >> low); }
    // From place 0 of one block to a place of another, for all elements of the first one.
    using way = std::uint64_t;
    static way between(Element* from, Element* to, std::size_t place) noexcept { return located(to, place).bits_ - located(from, 0).bits_; }
    located moved(way w) const noexcept { located e; e.bits_ = bits_ + w; return e; }
#else
    Element* e_ = nullptr;
    std::size_t place_ = 0;

public:
    located() = default;
    located(Element* e, std::size_t place) noexcept : e_(e), place_(place) {}
    Element* get() const noexcept { return e_; }
    std::size_t place() const noexcept { return place_; }
    struct way { std::uintptr_t bytes; std::size_t places; };
    static way between(Element* from, Element* to, std::size_t place) noexcept { return {reinterpret_cast<std::uintptr_t>(to) - reinterpret_cast<std::uintptr_t>(from), place}; }
    located moved(way w) const noexcept { return {reinterpret_cast<Element*>(reinterpret_cast<std::uintptr_t>(e_) + w.bytes), place_ + w.places}; }
#endif
    Element* operator->() const noexcept { return get(); }
    static constexpr bool busy() noexcept { return Element::busy; } // A function, because Element is complete only later.
    friend bool operator==(const located&, const located&) = default;
};

// The same with the block, for code that is inlined. Not for calls, which would pass it in memory.
template<class Element> struct block;
template<class Element>
struct spot {
    Element* e = nullptr;
    block<Element>* in = nullptr;
    std::size_t place = 0;

    spot() = default;
    spot(block<Element>* b, std::size_t i) noexcept : e(b->at(i)), in(b), place(i) {}
    explicit spot(located<Element> at) noexcept : e(at.get()), in(block<Element>::of(at)), place(at.place()) {}
    located<Element> packed() const noexcept { return {e, place}; }
    operator located<Element>() const noexcept { return packed(); }
    Element* get() const noexcept { return e; }
};

// Busy elements take their place before they are made, and give it back after they are
// destroyed. Their blocks have a bit for each place that is taken.
template<bool> struct taken_places { std::uint64_t unused, taken; }; // So the header is a multiple of 16 bytes.
template<> struct taken_places<false> {};

// Up to 64 elements that never move, and a bit for each one that is alive.
// Every block on the main list has a live element, so walking that list costs
// time in proportion to the elements, however many were erased.
template<class Element>
struct block : taken_places<Element::busy> {
    block *open_next, *open_prev; // Blocks with room.
    std::uint64_t full;
    // An element with memory of its own has only these in front.
    block *next, *prev;           // All blocks, oldest first.
    std::uint64_t live;           // Close to the first element, which is often on the same cache line.

    static constexpr std::size_t align = std::max(alignof(Element), std::size_t{16});
    static constexpr std::size_t header() noexcept { return (sizeof(block) + align - 1) / align * align; }

    Element* at(std::size_t i) noexcept { return reinterpret_cast<Element*>(reinterpret_cast<std::byte*>(this) + header()) + i; }
    // The places that a new element can't have.
    std::uint64_t used() const noexcept {
        if constexpr (Element::busy) return this->taken;
        else return live;
    }
    static block* of(located<Element> e) noexcept {
        return reinterpret_cast<block*>(reinterpret_cast<std::byte*>(e.get() - e.place()) - header());
    }
};

// One element with memory of its own, which can move to another container. See nodes.hpp.
// Whether hashes are saved can differ between those containers, so there is always room for one.
template<class Value, class Allocator>
struct lone {
    using plain = element<Value, false, Allocator>;
    static constexpr std::size_t align = std::max(alignof(Value), sizeof(void*));
    static constexpr std::size_t links = block<plain>::header() - sizeof(block<plain>) + 2 * sizeof(void*) + sizeof(std::uint64_t); // From next on.
    static constexpr std::size_t before = (align + links + align - 1) / align * align;
    struct alignas(align) memory { std::byte bytes[(before + sizeof(Value) + align - 1) / align * align]; };
    using traits = typename std::allocator_traits<Allocator>::template rebind_traits<memory>;

    static Value* allocate(const Allocator& alloc) {
        typename traits::allocator_type a(alloc);
        return reinterpret_cast<Value*>(std::to_address(traits::allocate(a, 1))->bytes + before);
    }

    // What a node handle has to know.
    static Value& value(void* v) noexcept { return *static_cast<Value*>(v); }
    static void free(const Allocator& alloc, void* v) noexcept {
        typename traits::allocator_type a(alloc);
        auto start = reinterpret_cast<std::uintptr_t>(v) - before;
#if defined(__GNUC__)
        __asm__("" : "+r"(start)); // GCC warns about freeing the middle of a block, as the table's block starts earlier.
#endif
        auto* const m = reinterpret_cast<memory*>(start);
        traits::deallocate(a, std::pointer_traits<typename traits::pointer>::pointer_to(*m), 1);
    }
    template<class Handle> static Handle make(Value* v, const Allocator& alloc) { return Handle(v, alloc); }
    template<class Handle> static Value* look(const Handle& h) noexcept { return static_cast<Value*>(h.place_); }
    template<class Handle> static void forget(Handle& h) noexcept { h.forget(); }
};

// For nodes::linked. Its name is what files and libraries know such tables by.
template<class Value, bool SavesHash, class Allocator>
struct VIBES_SHARED hash_nodes {
    using element = hashing::element<Value, false, Allocator>; // Where hashes are saved can differ.
    static const void* code() noexcept;
};

template<class Element, class Lone, class Nodes>
class arena {
    using block = hashing::block<Element>;
    // A function, because MSVC computes constants at once, and an element can still be incomplete here.
    static constexpr std::size_t most() noexcept { return std::clamp<std::size_t>(32 * 1024 / sizeof(Element), 1, 64); }

    block* last_ = nullptr;
    block* open_ = nullptr;
    block* spare_ = nullptr; // One emptied block, so that erase and insert in turn do not allocate.
    block* first_ = nullptr; // Last, since a search among a few elements needs it and the members that follow the arena.

    friend struct inspect;

public:
    block* first() const noexcept { return first_; }

    // A free place. It is not taken until commit(). size() is only asked when
    // that takes a new block, and says how many elements to make room for.
    template<class A, class Size>
    [[gnu::always_inline]] spot<Element> reserve(const A& alloc, Size size) {
        while (!open_) [[unlikely]] {
            if constexpr (!Element::busy) add_block(alloc, size);
            else if (block* const own = new_block(alloc, size)) [[unlikely]] return {own, 0}; // Every small map takes one.
        }
        block* const b = open_;
        const auto i = static_cast<std::size_t>(std::countr_zero(~b->used()));
        if constexpr (Element::busy) {
            b->taken |= std::uint64_t{1} << i;
            if (b->taken == b->full) close(b);
        }
        ::new (static_cast<void*>(b->at(i))) Element;
        return {b, i};
    }
    // A quiet element's block is still the open one. Loops that copy a table are faster if they read
    // that again, but Clang's loops that erase and insert in turn are slower.
    template<bool Again = false>
    void commit(const spot<Element>& at) noexcept {
        block* const b = Again && !Element::busy ? open_ : at.in;
        if (!b->live) [[unlikely]] {
            b->prev = last_;
            b->next = nullptr;
            (last_ ? last_->next : first_) = b;
            last_ = b;
            if constexpr (!Element::busy) if (alone()) [[unlikely]] {
                b->live = 1;
                open_ = nullptr;
                return;
            }
        }
        b->live |= std::uint64_t{1} << at.place;
        if (!Element::busy && b->live == b->full) close(b);
    }
    template<class A>
    void remove(const A& alloc, const spot<Element>& at) noexcept {
        block* b = at.in;
        const std::uint64_t before = b->live, left = before & ~(std::uint64_t{1} << at.place);
        if (!left) [[unlikely]] return remove_last(alloc, b);
        if (before == b->full) open(b);
        b->live = left;
    }
    // For busy elements the same in two steps, before and after one is destroyed.
    void unlist(const spot<Element>& at) noexcept {
        block* b = at.in;
        b->live &= ~(std::uint64_t{1} << at.place);
        if (!b->live) [[unlikely]] unlink(b);
    }
    template<class A>
    void give_back(const A& alloc, const spot<Element>& at) noexcept {
        block* b = at.in;
        if (alone()) [[unlikely]] return code<A>()->drop(alloc, b);
        if (b->taken == b->full) open(b);
        b->taken &= ~(std::uint64_t{1} << at.place);
        if (!b->taken) [[unlikely]] give_up(alloc, b);
    }
    // Frees the blocks of an arena that holds nothing and ends here.
    template<class A>
    void free_unused(const A& alloc) noexcept {
        if (spare_) [[unlikely]] return release(alloc);
        if (open_) deallocate(alloc, open_);
    }
    // Frees the blocks. The values must be gone already.
    template<class A>
    void release(const A& alloc) noexcept {
        if (spare_) return release_spare(alloc);
        release_blocks(alloc);
    }

    // Keep b for the next insertion, if the elements share blocks.
    template<class A>
    void release_but_one(const A& alloc, block* b) noexcept {
        if (!b || alone()) return release(alloc);
        unlink(b);
        if (open_ == b) open_ = b->open_next; // release() only looks at whether the first one is empty.
        release(alloc);
        b->live = 0;
        if constexpr (Element::busy) b->taken = 0;
        b->open_next = b->open_prev = nullptr;
        open_ = b;
    }

    // The only block if it has room for n elements, else null.
    block* only(std::size_t n) const noexcept {
        block* const b = first_;
        return b && b == last_ && !spare_ && (!open_ || (open_ == b && !b->open_next)) && b->full >> (n - 1) ? b : nullptr;
    }
    bool has_memory() const noexcept { return first_ || open_ || spare_; }
    // Fills an arena without blocks with one that has n places.
    template<class A>
    static block* make_block(const A& alloc, std::size_t n) {
        block* const b = static_cast<block*>(allocate_block(alloc, block::header() + n * sizeof(Element)));
        ::new (static_cast<void*>(b)) block;
        if constexpr (Element::busy) b->taken = 0;
        b->live = 0;
        b->full = ~std::uint64_t{0} >> (64 - n);
        return b;
    }
    void use_only(block* b, std::uint64_t live) noexcept {
        b->live = live;
        b->next = b->prev = b->open_next = b->open_prev = nullptr;
        first_ = last_ = b;
        open_ = live == b->full ? nullptr : b;
    }
    template<class A>
    void discard_unused(const A& alloc) noexcept {
        if (spare_) deallocate(alloc, std::exchange(spare_, nullptr));
        if (open_ && !open_->live) {
            block* b = open_;
            close(b);
            deallocate(alloc, b);
        }
    }
    // For a larger copy: takes out all blocks that have elements and frees the others.
    template<class A>
    block* take_blocks(const A& alloc) noexcept {
        if (spare_) deallocate(alloc, spare_);
        if (open_ && !open_->live) deallocate(alloc, open_);
        return std::exchange(*this, arena()).first_;
    }
    void add_last(block* b) noexcept {
        b->next = nullptr;
        b->prev = last_;
        (last_ ? last_->next : first_) = b;
        last_ = b;
    }
    void open_all() noexcept { for (block* b = first_; b; b = b->next) if (b->live != b->full) open(b); }
    template<class A>
    static void give_back_block(const A& alloc, block* b) noexcept { deallocate(alloc, b); }
    static constexpr std::size_t most_in_block() noexcept { return most(); }

    // Whether each element has memory of its own. Such an arena has no open blocks, except
    // for an element that isn't committed yet, and never a spare one. Instead spare_ says what
    // it does differently, with the lowest bit set.
    bool alone() const noexcept { return reinterpret_cast<std::uintptr_t>(spare_) & 1; }
    void be_alone(const void* code) noexcept { spare_ = reinterpret_cast<block*>(reinterpret_cast<std::uintptr_t>(code) | 1); }
    template<class A>
    struct alignas(8) alone_code {
        block* (*add)(arena&, const A&);
        void (*drop)(const A&, block*) noexcept;
        void (*release)(arena&, const A&) noexcept;

        static const alone_code* all() noexcept {
            static constexpr alone_code code{
                [](arena& a, const A& alloc) { return a.add_alone(alloc); },
                [](const A& alloc, block* b) noexcept { Lone::free(alloc, std::addressof(b->at(0)->value)); },
                [](arena& a, const A& alloc) noexcept { a.release_alone(alloc); }};
            return &code;
        }
    };
    // Take the block of an element out, or add one that comes from elsewhere.
    void let_go(located<Element> e) noexcept { unlink(block::of(e)); }
    located<Element> take_in(void* v) noexcept { // Its type can be incomplete here.
        const located<Element> e(reinterpret_cast<Element*>(static_cast<std::byte*>(v) - Element::offset), 0);
        block* b = block::of(e); // Nothing is made with new, or GCC drops what was just written to the value.
        b->live = 1;
        b->prev = last_;
        b->next = nullptr;
        (last_ ? last_->next : first_) = b;
        last_ = b;
        return e;
    }

private:
    // std::allocator only calls operator new, which aligns well enough for most types. Without it,
    // what the allocator needs back is kept in front of the block.
    template<class A>
    static constexpr bool direct = std::is_same_v<A, std::allocator<typename A::value_type>> && block::align <= __STDCPP_DEFAULT_NEW_ALIGNMENT__;
    template<class A>
    static void* allocate_block(const A& alloc, std::size_t bytes) {
        if constexpr (direct<A>) return ::operator new(bytes);
        else return hashing::allocate(alloc, bytes, block::align);
    }
    template<class A>
    static void deallocate(const A& alloc, block* b) noexcept {
        if constexpr (direct<A>) ::operator delete(b);
        else hashing::deallocate(alloc, b);
    }
    template<class A>
    const alone_code<A>* code() const noexcept { return reinterpret_cast<const alone_code<A>*>(reinterpret_cast<std::uintptr_t>(spare_) - 1); }
    void unlink(block* b) noexcept {
        (b->prev ? b->prev->next : first_) = b->next;
        (b->next ? b->next->prev : last_) = b->prev;
    }
    template<class A>
    [[gnu::noinline]] void remove_last(const A& alloc, block* b) noexcept {
        unlink(b);
        if (alone()) [[unlikely]] return code<A>()->drop(alloc, b);
        if (b->live == b->full) open(b);
        b->live = 0;
        give_up(alloc, b);
    }
    template<class A>
    void release_alone(const A& alloc) noexcept {
        if (open_) Lone::free(alloc, std::addressof(open_->at(0)->value));
        for (block* b = first_; b;) Lone::free(alloc, std::addressof(std::exchange(b, b->next)->at(0)->value));
        *this = arena();
    }
    template<class A>
    block* add_alone(const A& alloc) {
        auto* const v = reinterpret_cast<std::byte*>(Lone::allocate(alloc));
        block* b = block::of({::new (static_cast<void*>(v - Element::offset)) Element, 0});
        b->live = 0;
        if constexpr (!Element::busy) open_ = b;
        return b;
    }

    // Nothing is left in an open block.
    template<class A>
    void give_up(const A& alloc, block* b) noexcept {
        if (b == open_ && !b->open_next) return; // Still the block to fill next.
        close(b);
        keep(alloc, b);
    }
    template<class A>
    void release_blocks(const A& alloc) noexcept {
        if (open_ && !open_->used()) deallocate(alloc, open_);
        for (block* b = first_; b;) deallocate(alloc, std::exchange(b, b->next));
        *this = arena();
    }
    // A call, because an empty block to spare is rare.
    template<class A>
    [[gnu::noinline]] void release_spare(const A& alloc) noexcept {
        if (alone()) [[unlikely]] return code<A>()->release(*this, alloc);
        deallocate(alloc, spare_);
        release_blocks(alloc);
    }
    template<class A>
    void keep(const A& alloc, block* b) noexcept {
        if (spare_) deallocate(alloc, b);
        else spare_ = b;
    }
    // Only the first open block may be empty, so release() can find it.
    void open(block* b) noexcept {
        block* before = open_ && !open_->used() ? open_ : nullptr;
        b->open_prev = before;
        b->open_next = before ? before->open_next : open_;
        if (b->open_next) b->open_next->open_prev = b;
        (before ? before->open_next : open_) = b;
    }
    void close(block* b) noexcept {
        (b->open_prev ? b->open_prev->open_next : open_) = b->open_next;
        if (b->open_next) b->open_next->open_prev = b->open_prev;
    }
    // A call, so that reserve() stays small enough to inline.
    template<class A, class Size>
    [[gnu::noinline]] block* add_block(const A& alloc, Size size) { return new_block(alloc, size); }
    // Returns the block if it is for one element that has memory of its own.
    template<class A, class Size>
    block* new_block(const A& alloc, Size size) {
        block* b = spare_;
        if (!b) {
            if (!first_) if (const void* c = nodes::wanted_code<Nodes>()) [[unlikely]] {
                be_alone(c);
                return code<A>()->add(*this, alloc);
            }
            const std::size_t n = std::min<std::size_t>(most(), size());
            b = make_block(alloc, n); // Whoever links it sets the pointers.
            if (Element::busy && open_) return keep(alloc, b), nullptr; // The allocator has used the container.
        } else {
            if (alone()) [[unlikely]] return code<A>()->add(*this, alloc);
            spare_ = nullptr;
        }
        open(b);
        return nullptr;
    }
};

template<class Value, bool SavesHash, class Allocator>
const void* hash_nodes<Value, SavesHash, Allocator>::code() noexcept {
    return arena<hashing::element<Value, SavesHash, Allocator>, lone<Value, Allocator>, hash_nodes>::template alone_code<Allocator>::all();
}

// Reading goes straight to the element, as with a pointer. Only ++ needs the
// block, and finding it here lets a loop over a block keep it in a register.
template<class Value, class Element>
class stable_iterator {
public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = std::remove_const_t<Value>;
    using difference_type = std::ptrdiff_t;
    using pointer = Value*;
    using reference = Value&;

    stable_iterator() = default;
    template<class Other> requires (std::is_const_v<Value> && std::is_same_v<Other, std::remove_const_t<Value>>)
    stable_iterator(const stable_iterator<Other, Element>& o) noexcept : at_(o.at_), block_(o.block_), place_(o.place_) {}

    reference operator*() const noexcept { return at_->value; }
    pointer operator->() const noexcept { return std::addressof(**this); }

    stable_iterator& operator++() noexcept {
        // Keep the remaining bits at their absolute positions, even at slot 63.
        if (const std::uint64_t m = block_->live & (~std::uint64_t{1} << place_)) [[likely]] {
            place_ = static_cast<std::size_t>(std::countr_zero(m));
            at_ = block_->at(place_);
        } else *this = stable_iterator(block_->next);
        return *this;
    }
    stable_iterator operator++(int) noexcept { stable_iterator old = *this; ++*this; return old; }

    friend bool operator==(const stable_iterator& a, const stable_iterator& b) noexcept { return a.at_ == b.at_; }

private:
    template<class, class> friend class stable_iterator;
    template<class, class, class, class, class> friend class stable_table;
    using block = hashing::block<Element>;

    explicit stable_iterator(block* b) noexcept : block_(b) {
        if (!b) return;
        place_ = static_cast<std::size_t>(std::countr_zero(b->live));
        at_ = b->at(place_);
    }
    stable_iterator(block* b, std::size_t place) noexcept : at_(b->at(place)), block_(b), place_(place) {}
    explicit stable_iterator(const spot<Element>& at) noexcept : at_(at.e), block_(at.in), place_(at.place) {}
    explicit stable_iterator(located<Element> e) noexcept : at_(e.get()), block_(block::of(e)), place_(e.place()) {}
    located<Element> get() const noexcept { return {at_, place_}; }

    Element* at_ = nullptr;
    block* block_ = nullptr;
    std::size_t place_ = 0;
};

// ------------------------------------------------------------- member types

template<class Key, class Mapped>
struct stable_types {
    using value_type = std::pair<const Key, Mapped>;
    using mapped_type = Mapped;
    static constexpr bool is_map = true;
    static const Key& key_of(const value_type& v) noexcept { return v.first; }
};
template<class Key>
struct stable_types<Key, void> {
    using value_type = Key;
    static constexpr bool is_map = false;
    static const Key& key_of(const Key& k) noexcept { return k; }
};

template<class I>
concept input_iterator = requires { typename std::iterator_traits<I>::iterator_category; };

template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class multi_table; // With equal keys, see multi_table.hpp.

template<class Key, class Hash, class Equal>
inline constexpr bool saves_hash = !std::is_nothrow_invocable_v<const Hash&, const Key&> || !(plain_key<Key, Hash, Equal> || std::is_scalar_v<Key>);

// Elements in an arena, and a table of pointers to them. Integer keys are also
// copied into the table, so that a search touches an element only to return it.
template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class stable_table : public stable_types<Key, Mapped> {
    using types = stable_types<Key, Mapped>;
    using types::is_map;
    using value = typename types::value_type;

    // Erasing by iterator has to find the pointer again and must not throw.
    static constexpr bool keeps_keys = plain_key<Key, Hash, Equal>;
    static constexpr std::size_t most_few = VIBES_MOST_WITHOUT_HASH;
    // Up to so many elements need no table either, only their block. index_ then has no memory and just counts them.
    // With integer keys a table compares many at once, so only a single one does better without.
    static constexpr std::size_t most_unplaced = keeps_keys ? 1 : most_few;
    // Otherwise a few elements are compared by hash as well.
    static constexpr bool only_keys = keys_suffice<Key, Hash, Equal>;
    static constexpr bool saves_hash = hashing::saves_hash<Key, Hash, Equal>;

    using element = hashing::element<value, saves_hash, Allocator>;
    using block = hashing::block<element>;
    using lone = hashing::lone<value, Allocator>;
    using nodes_kind = hash_nodes<value, saves_hash, Allocator>;
    using place_of = located<element>;
    using spot = hashing::spot<element>;
    using index = table<std::conditional_t<keeps_keys, key_groups<Key, place_of>, tag_groups<place_of>>, keeps_keys>;
    using alloc_traits = std::allocator_traits<Allocator>;

    template<class Q>
    static constexpr bool other_key = !keeps_keys && transparent<Hash> && transparent<Equal>;

    friend struct inspect;
    template<class, class, class, class, class> friend class stable_table; // To merge.
    template<class, class, class, class, class> friend class multi_table;

public:
    using key_type = Key;
    using value_type = value;
    using hasher = Hash;
    using key_equal = Equal;
    using allocator_type = Allocator;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using reference = value_type&;
    using const_reference = const value_type&;
    using pointer = typename alloc_traits::pointer;
    using const_pointer = typename alloc_traits::const_pointer;
    using const_iterator = stable_iterator<const value_type, element>;
    using iterator = std::conditional_t<is_map, stable_iterator<value_type, element>, const_iterator>;
    using node_type = nodes::handle<lone, Key, Mapped, Allocator>;
    using insert_return_type = nodes::insert_result<iterator, node_type>;

    // ------------------------------------------------- construction

    stable_table() noexcept(std::is_nothrow_default_constructible_v<Hash> && std::is_nothrow_default_constructible_v<Equal> &&
                            std::is_nothrow_default_constructible_v<Allocator>)
        requires std::is_default_constructible_v<Hash> && std::is_default_constructible_v<Equal> && std::is_default_constructible_v<Allocator> = default;
    explicit stable_table(size_type buckets, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : hash_(hash), equal_(equal), alloc_(alloc) { if (buckets) rehash(buckets); }
    stable_table(size_type buckets, const Allocator& alloc) : stable_table(buckets, Hash(), Equal(), alloc) {}
    stable_table(size_type buckets, const Hash& hash, const Allocator& alloc) : stable_table(buckets, hash, Equal(), alloc) {}
    explicit stable_table(const Allocator& alloc) : stable_table(0, Hash(), Equal(), alloc) {}

    template<input_iterator I>
    stable_table(I first, I last, size_type buckets = 0, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : stable_table(buckets, hash, equal, alloc) { insert(first, last); }
    template<input_iterator I>
    stable_table(I first, I last, size_type buckets, const Allocator& alloc) : stable_table(first, last, buckets, Hash(), Equal(), alloc) {}
    template<input_iterator I>
    stable_table(I first, I last, size_type buckets, const Hash& hash, const Allocator& alloc) : stable_table(first, last, buckets, hash, Equal(), alloc) {}
    stable_table(std::initializer_list<value_type> values, size_type buckets = 0, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : stable_table(values.begin(), values.end(), buckets, hash, equal, alloc) {}
    stable_table(std::initializer_list<value_type> values, size_type buckets, const Allocator& alloc) : stable_table(values, buckets, Hash(), Equal(), alloc) {}
    stable_table(std::initializer_list<value_type> values, size_type buckets, const Hash& hash, const Allocator& alloc)
        : stable_table(values, buckets, hash, Equal(), alloc) {}
    template<input_iterator I>
    stable_table(I first, I last, const Allocator& alloc) : stable_table(first, last, 0, Hash(), Equal(), alloc) {}
    stable_table(std::initializer_list<value_type> values, const Allocator& alloc) : stable_table(values, 0, Hash(), Equal(), alloc) {}
#if VIBES_CPP23_RANGES
    template<elements_of<value_type> R>
    stable_table(std::from_range_t, R&& r, size_type buckets = 0, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : stable_table(buckets, hash, equal, alloc) { insert_range(std::forward<R>(r)); }
    template<elements_of<value_type> R>
    stable_table(std::from_range_t, R&& r, size_type buckets, const Allocator& alloc) : stable_table(std::from_range, std::forward<R>(r), buckets, Hash(), Equal(), alloc) {}
    template<elements_of<value_type> R>
    stable_table(std::from_range_t, R&& r, size_type buckets, const Hash& hash, const Allocator& alloc)
        : stable_table(std::from_range, std::forward<R>(r), buckets, hash, Equal(), alloc) {}
    template<elements_of<value_type> R>
    stable_table(std::from_range_t, R&& r, const Allocator& alloc) : stable_table(std::from_range, std::forward<R>(r), 0, Hash(), Equal(), alloc) {}
#endif

    stable_table(const stable_table& o)
        : stable_table(0, o.hash_, o.equal_, alloc_traits::select_on_container_copy_construction(o.alloc_)) { copy_elements(o); }
    stable_table(const stable_table& o, const std::type_identity_t<Allocator>& alloc) : stable_table(0, o.hash_, o.equal_, alloc) { copy_elements(o); }

    stable_table(stable_table&& o) noexcept(std::is_nothrow_copy_constructible_v<Hash> && std::is_nothrow_copy_constructible_v<Equal>)
        : hash_(o.hash_), equal_(o.equal_), alloc_(std::move(o.alloc_)) { steal(o); }
    stable_table(stable_table&& o, const std::type_identity_t<Allocator>& alloc)
        noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_copy_constructible_v<Hash> && std::is_nothrow_copy_constructible_v<Equal>) : stable_table(0, o.hash_, o.equal_, alloc) {
        // With interchangeable allocators a move-only key need never move from const.
        if (same_alloc(o)) steal(o);
        else if constexpr (!alloc_traits::is_always_equal::value) move_elements(o);
    }

    ~stable_table() {
        if constexpr (std::is_trivially_destructible_v<value_type> && !busy()) destroy_here();
        else if (empty() && !index_.allocated()) arena_.free_unused(alloc_); // As with many small maps.
        else destroy_rest();
    }

    stable_table& operator=(const stable_table& o) {
        if (this == std::addressof(o)) return *this;
        if constexpr (!busy() && std::is_nothrow_copy_assignable_v<Hash> && std::is_nothrow_copy_assignable_v<Equal>) {
            if (copy_as_it_is(o) || copy_blocks(o)) {
                hash_ = o.hash_;
                equal_ = o.equal_;
                return *this;
            }
        }
        bool keeps_memory = true;
        if constexpr (alloc_traits::propagate_on_container_copy_assignment::value) keeps_memory = same_alloc(o);
        if (restless()) clear();
        else if (keeps_memory) empty_out(o);
        else destroy();
        if constexpr (alloc_traits::propagate_on_container_copy_assignment::value) alloc_ = o.alloc_;
        hash_ = o.hash_;
        equal_ = o.equal_;
        copy_elements(o);
        return *this;
    }
    stable_table& operator=(stable_table&& o) noexcept((alloc_traits::is_always_equal::value || alloc_traits::propagate_on_container_move_assignment::value) &&
                                                       std::is_nothrow_move_assignable_v<Hash> &&
                                                       std::is_nothrow_move_assignable_v<Equal>) {
        if (this == std::addressof(o)) return *this;
        constexpr bool new_alloc = alloc_traits::propagate_on_container_move_assignment::value;
        // As in m = map(). An element that is being made or erased keeps its memory.
        const bool reset = restless() && o.empty() && (!new_alloc || same_alloc(o));
        if (reset) clear();
        else destroy();
        hash_ = std::move(o.hash_);
        equal_ = std::move(o.equal_);
        if (reset) {
            note_change(); // The hash function may be another one.
            return *this;
        }
        if constexpr (new_alloc) {
            alloc_ = std::move(o.alloc_);
            steal(o);
        } else if (same_alloc(o)) steal(o);
        else if constexpr (!alloc_traits::is_always_equal::value) move_elements(o);
        return *this;
    }
    stable_table& operator=(std::initializer_list<value_type> values) {
        clear();
        insert(values.begin(), values.end());
        return *this;
    }

    allocator_type get_allocator() const noexcept { return alloc_; }
    hasher hash_function() const { return hash_; }
    key_equal key_eq() const { return equal_; }

    // ---------------------------------------------------- iteration

    iterator begin() noexcept { return iterator(arena_.first()); }
    iterator end() noexcept { return iterator(); }
    const_iterator begin() const noexcept { return const_iterator(arena_.first()); }
    const_iterator end() const noexcept { return const_iterator(); }
    const_iterator cbegin() const noexcept { return begin(); }
    const_iterator cend() const noexcept { return end(); }

    [[nodiscard]] bool empty() const noexcept { return index_.size() == 0; }
    size_type size() const noexcept { return index_.size(); }
    size_type max_size() const noexcept {
        return std::min<size_type>(alloc_traits::max_size(alloc_), static_cast<size_type>(std::numeric_limits<difference_type>::max()) / (sizeof(element) + 2 * sizeof(void*)));
    }

    // ------------------------------------------------------- lookup

    [[gnu::always_inline]] iterator find(const Key& k) { return find_here<iterator>(k); }
    [[gnu::always_inline]] const_iterator find(const Key& k) const { return find_here<const_iterator>(k); }
    bool contains(const Key& k) const {
        if constexpr (keeps_keys) {
            if (!index_.allocated()) [[unlikely]] return is_lone(k);
            return index_.template lookup_key<false>(hash_with(hash_, k), k);
        } else return find_key<const_iterator>(k) != const_iterator();
    }
    // Count each query that is present, including repeated keys.
    size_type count_present(std::span<const Key> keys) const {
        size_type total = 0;
        if constexpr (keeps_keys) {
            constexpr std::size_t distance = 32;
            // Half a MiB of key lines. With fewer, looking ahead gains nothing.
            constexpr std::size_t large = 8192;
            if (keys.size() >= distance * 2 && index_.groups() >= large) {
                // Keep one home line in flight per hash. Compute each hash once
                // and consume the saved ones in order, even after the last prefetch.
                std::uint64_t hashes[distance];
                for (std::size_t i = 0; i < distance; ++i) {
                    hashes[i] = hash_with(hash_, keys[i]);
                    index_.prefetch_home(hashes[i]);
                }
                std::size_t i = 0;
                for (; i < keys.size() - distance; ++i) {
                    const auto h = hash_with(hash_, keys[i + distance]);
                    index_.prefetch_home(h);
                    const auto saved = std::exchange(hashes[i % distance], h);
                    total += index_.template lookup_key<false>(saved, keys[i]);
                }
                for (; i < keys.size(); ++i)
                    total += index_.template lookup_key<false>(hashes[i % distance], keys[i]);
                return total;
            }
        }
        for (const auto& k : keys) total += contains(k);
        return total;
    }
    size_type count(const Key& k) const { return contains(k); }
    std::pair<iterator, iterator> equal_range(const Key& k) { return just(find(k)); }
    std::pair<const_iterator, const_iterator> equal_range(const Key& k) const { return just(find(k)); }

    template<class Q> requires other_key<Q> iterator find(const Q& q) { return to(look_up(q)); }
    template<class Q> requires other_key<Q> const_iterator find(const Q& q) const { return to(look_up(q)); }
    template<class Q> requires other_key<Q> bool contains(const Q& q) const { return look_up(q).get(); }
    template<class Q> requires other_key<Q> size_type count(const Q& q) const { return contains(q); }
    template<class Q> requires other_key<Q> std::pair<iterator, iterator> equal_range(const Q& q) { return just(find(q)); }
    template<class Q> requires other_key<Q> std::pair<const_iterator, const_iterator> equal_range(const Q& q) const { return just(find(q)); }

    template<class T = types> typename T::mapped_type& at(const Key& k) { return existing(k)->value.second; }
    template<class T = types> const typename T::mapped_type& at(const Key& k) const { return existing(k)->value.second; }
    template<class T = types> typename T::mapped_type& operator[](const Key& k) { return try_emplace(k).first->second; }
    template<class T = types> typename T::mapped_type& operator[](Key&& k) { return try_emplace(std::move(k)).first->second; }

    // ---------------------------------------------------- insertion

    std::pair<iterator, bool> insert(const value_type& v) { return insert_with(types::key_of(v), v); }
    std::pair<iterator, bool> insert(value_type&& v) { return insert_with(types::key_of(v), std::move(v)); }
    template<class P> requires (is_map && std::is_constructible_v<value_type, P&&> && !std::is_same_v<std::remove_cvref_t<P>, value_type>)
    std::pair<iterator, bool> insert(P&& p) { return emplace(std::forward<P>(p)); }
    iterator insert(const_iterator, const value_type& v) { return insert(v).first; }
    iterator insert(const_iterator, value_type&& v) { return insert(std::move(v)).first; }
    template<class P> requires (is_map && std::is_constructible_v<value_type, P&&> && !std::is_same_v<std::remove_cvref_t<P>, value_type>)
    iterator insert(const_iterator, P&& p) { return emplace(std::forward<P>(p)).first; }
    template<input_iterator I>
    void insert(I first, I last) {
        if constexpr (std::forward_iterator<I>) {
            // Repeated keys are common, so room for all of them could be far too much.
            if (empty()) reserve(static_cast<size_type>(std::distance(first, last)) / 2);
        }
        for (; first != last; ++first) emplace(*first);
    }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }
#if VIBES_CPP23_RANGES
    template<elements_of<value_type> R>
    void insert_range(R&& r) {
        if constexpr (std::ranges::common_range<R> && input_iterator<std::ranges::iterator_t<R>>) insert(std::ranges::begin(r), std::ranges::end(r));
        else for (auto&& v : r) emplace(std::forward<decltype(v)>(v));
    }
#endif

    template<class... Args>
    std::pair<iterator, bool> emplace(Args&&... args) {
        if constexpr (just_one<value_type, Args...>) return insert(std::forward<Args>(args)...);
        else if constexpr (is_map && first_of_two<Key, Args...>) return try_emplace(std::forward<Args>(args)...);
        else if constexpr (busy()) return add_busy<false, false>(0, std::forward<Args>(args)...);
        else if constexpr (!(quiet<Args> && ...)) return insert(value(std::forward<Args>(args)...));
        else {
            // The key is known only once the element exists.
            pending made(*this, std::forward<Args>(args)...);
            std::uint64_t h = 0;
            const Key& k = types::key_of(made.at.get()->value);
            const place_of e = keeps_keys || few() ? look_before_adding(k, h) : look_up(k, h = hash_with(hash_, k));
            if (e.get()) return {iterator(e), false};
            return {link(made, h), true};
        }
    }
    template<class... Args>
    iterator emplace_hint(const_iterator, Args&&... args) { return emplace(std::forward<Args>(args)...).first; }

    template<class... Args> requires is_map
    std::pair<iterator, bool> try_emplace(const Key& k, Args&&... args) {
        return insert_with(k, std::piecewise_construct, std::forward_as_tuple(k), std::forward_as_tuple(std::forward<Args>(args)...));
    }
    template<class... Args> requires is_map
    std::pair<iterator, bool> try_emplace(Key&& k, Args&&... args) {
        return insert_with(k, std::piecewise_construct, std::forward_as_tuple(std::move(k)), std::forward_as_tuple(std::forward<Args>(args)...));
    }
    template<class... Args> requires is_map
    iterator try_emplace(const_iterator, const Key& k, Args&&... args) { return try_emplace(k, std::forward<Args>(args)...).first; }
    template<class... Args> requires is_map
    iterator try_emplace(const_iterator, Key&& k, Args&&... args) { return try_emplace(std::move(k), std::forward<Args>(args)...).first; }
    template<class M> requires is_map
    std::pair<iterator, bool> insert_or_assign(const Key& k, M&& m) {
        std::uint64_t h = 0;
        if (const place_of e = look_before_adding(k, h); e.get()) return assign(e, std::forward<M>(m));
        return add<true>(h, std::piecewise_construct, std::forward_as_tuple(k), std::forward_as_tuple(std::forward<M>(m)));
    }
    template<class M> requires is_map
    std::pair<iterator, bool> insert_or_assign(Key&& k, M&& m) {
        std::uint64_t h = 0;
        if (const place_of e = look_before_adding(k, h); e.get()) return assign(e, std::forward<M>(m));
        return add<true>(h, std::piecewise_construct, std::forward_as_tuple(std::move(k)), std::forward_as_tuple(std::forward<M>(m)));
    }
    template<class M> requires is_map
    iterator insert_or_assign(const_iterator, const Key& k, M&& m) { return insert_or_assign(k, std::forward<M>(m)).first; }
    template<class M> requires is_map
    iterator insert_or_assign(const_iterator, Key&& k, M&& m) { return insert_or_assign(std::move(k), std::forward<M>(m)).first; }

    // ------------------------------------------------------ removal

    // Inlined, because a call takes the iterator from memory, where it was often written only just before.
    [[gnu::always_inline]] iterator erase(const_iterator pos) noexcept {
        const_iterator after = pos;
        ++after;
        if (busy() && most_unplaced && !index_.allocated()) remove_unplaced(spot(pos.block_, pos.place_));
        else remove(pos.block_, pos.place_);
        return writable(after);
    }
    [[gnu::always_inline]] iterator erase(iterator pos) noexcept requires is_map { return erase(const_iterator(pos)); }
    iterator erase(const_iterator first, const_iterator last) noexcept {
        while (first != last) first = erase(first);
        return writable(first);
    }
    size_type erase(const Key& k) {
        if constexpr (keeps_keys) {
            place_of e; // By value, as a destructor may change the table.
            if (!index_.allocated()) [[unlikely]] {
                e = look_at_lone(k);
                if (!e.get()) return 0;
                index_.uncount_one();
            } else {
                auto* cell = index_.remove_key(hash_with(std::as_const(hash_), k), k);
                if (!cell) return 0;
                e = *cell;
            }
            destroy_element(spot(e));
        } else if (index_.allocated() && standard_text_hash<Hash> ? size() <= 20 && long_text(k) : few()) {
            // Not look_up(), because after an erasure the elements are rarely side by side.
            const place_of e = only_keys ? look_through_keys(k) : look_for(k);
            if (!e.get()) return 0;
            remove(block::of(e), e.place());
        } else {
            const std::size_t pos = search(k, hash_with(hash_, k));
            if (pos == npos) return 0;
            unlink(pos, *index_.cell(pos));
        }
        return 1;
    }

#if __cplusplus > 202002L
    // Not for what converts to an iterator, which means the element there.
    template<class Q> requires (other_key<Q> && !std::convertible_to<Q, iterator> && !std::convertible_to<Q, const_iterator>)
    size_type erase(Q&& q) {
        const place_of e = look_up(q);
        if (!e.get()) return 0;
        remove(e);
        return 1;
    }
#endif

    // ------------------------------------------------- node handles

    // An element leaves with its memory and can go to any container with the same elements
    // and an equal allocator. See nodes.hpp.
    node_type extract(const_iterator pos) {
        want();
        if (!arena_.alone()) nodes::refuse();
        node_type node = lone::template make<node_type>(std::addressof(pos.at_->value), alloc_);
        detach(pos.get());
        return node;
    }
    node_type extract(iterator pos) requires is_map { return extract(const_iterator(pos)); }
    node_type extract(const Key& k) {
        const const_iterator it = std::as_const(*this).find(k);
        return it == end() ? node_type() : extract(it);
    }
#if __cplusplus > 202002L
    template<class Q> requires (other_key<Q> && !std::convertible_to<Q, iterator> && !std::convertible_to<Q, const_iterator>)
    node_type extract(Q&& q) {
        const const_iterator it = std::as_const(*this).find(q);
        return it == end() ? node_type() : extract(it);
    }
#endif
    insert_return_type insert(node_type&& node) {
        want();
        insert_return_type r;
        if (node) {
            std::tie(r.position, r.inserted) = adopt(lone::look(node), [&] { lone::forget(node); });
            r.node = std::move(node);
        }
        return r;
    }
    iterator insert(const_iterator, node_type&& node) { return insert_kept(node); }

    template<class H, class E>
    void merge(stable_table<Key, Mapped, H, E, Allocator>& o) {
        if constexpr (std::is_same_v<stable_table<Key, Mapped, H, E, Allocator>, stable_table>) if (this == std::addressof(o)) return;
        take_new(o);
    }
    template<class H, class E>
    void merge(stable_table<Key, Mapped, H, E, Allocator>&& o) { merge(o); }
    template<class H, class E>
    void merge(multi_table<Key, Mapped, H, E, Allocator>& o) { take_new(o); }
    template<class H, class E>
    void merge(multi_table<Key, Mapped, H, E, Allocator>&& o) { take_new(o); }

    // Destructors must not use the container here, as with std.
    void clear() noexcept {
        if (restless()) [[unlikely]] return clear_restless();
        destroy_values();
        arena_.release(alloc_);
        index_.forget_all();
    }

    // Allocators don't throw when they are swapped, and unequal ones that stay behind are not allowed.
    void swap(stable_table& o) noexcept(std::is_nothrow_swappable_v<Hash> && std::is_nothrow_swappable_v<Equal>) {
        using std::swap;
        if constexpr (alloc_traits::propagate_on_container_swap::value) swap(alloc_, o.alloc_);
        swap(hash_, o.hash_);
        swap(equal_, o.equal_);
        swap(arena_, o.arena_);
        swap(index_, o.index_);
    }
    friend void swap(stable_table& a, stable_table& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

    friend bool operator==(const stable_table& a, const stable_table& b) { return a.equals(b); }

    // ------------------------------------------------------ buckets

private:
    // Not in the operator, because a friend of the table is no friend of its iterators.
    bool equals(const stable_table& o) const {
        if (size() != o.size()) return false;
        for (const_iterator x = begin(); x != end(); ++x) {
            const const_iterator it = o.find_same(*x.at_);
            if (it == o.end()) return false;
            // The search has compared the keys with ==, unless the program chose something else.
            if constexpr (!only_keys) {
                if (!(*it == *x)) return false;
            } else if constexpr (is_map) {
                if (!(it->second == x->second)) return false;
            }
        }
        return true;
    }

    // See bucket_shape in hash_table.hpp.
    bucket_shape shape_now() const noexcept { return index_.shape(std::max<size_type>(most_unplaced, 1)); }
    template<class H> // Hash, or no_hash if the elements know theirs.
    static std::uint64_t hash_by(const H& hash, const element* e) noexcept(saves_hash || std::is_nothrow_invocable_v<const Hash&, const Key&>) {
        if constexpr (saves_hash) return e->hash;
        else return hash_with(hash, types::key_of(e->value));
    }
    // f(element) for the elements of a bucket, as numbered when the table had the shape s. May visit
    // some twice if the table has grown since.
    template<class H, class F>
    static void each_in_bucket(const index& t, const H& hash, const bucket_shape& s, size_type bucket, F f) {
        t.each_near(s, bucket, [&](size_type pos) {
            const place_of e = *t.cell(pos);
            if constexpr (keeps_keys && !saves_hash) {
                if (index::bucket(s, hash_with(hash, t.key(pos))) == bucket) f(e);
            } else if (index::bucket(s, hash_by(hash, e.get())) == bucket) f(e);
        });
    }

public:
    // Goes through a bucket in the order of the addresses, which never change. Each step searches the
    // bucket again, unless there was nothing more when it got to its element. Without a table it goes
    // through the few elements in the order of the container.
    class const_local_iterator : follower {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = value;
        using difference_type = std::ptrdiff_t;
        using pointer = const value*;
        using reference = const value&;

        const_local_iterator() = default;
        reference operator*() const noexcept { return *at_; }
        pointer operator->() const noexcept { return at_.operator->(); }
        const_local_iterator& operator++() { advance(); return *this; }
        const_local_iterator operator++(int) { const_local_iterator old = *this; advance(); return old; }
        friend bool operator==(const const_local_iterator& a, const const_local_iterator& b) noexcept { return a.at_ == b.at_; }

    protected:
        friend class stable_table;
        const_local_iterator(const stable_table& t, size_type bucket) : hash_(t.hash_), shape_(t.shape_now()), bucket_(bucket) {
            if (t.empty()) return;
            if (!t.index_.allocated()) skip_other_buckets(at_ = t.cbegin());
            else if (step(t.index_)) this->follow(t.index_);
        }
        void advance() {
            if (this->following()) {
                if (!step(this->template table<index>())) this->leave();
            } else if (shape_.groups) skip_other_buckets(++at_);
            else at_ = const_iterator();
        }
        // Returns whether there is another one after that.
        bool step(const index& t) {
            place_of next, last;
            each_in_bucket(t, hash_.hash(), shape_, bucket_, [&](place_of e) {
                const std::less<element*> before;
                if (at_ != const_iterator() && !before(at_.get().get(), e.get())) return;
                if (!next.get() || before(e.get(), next.get())) next = e;
                if (!last.get() || before(last.get(), e.get())) last = e;
            });
            at_ = next.get() ? const_iterator(next) : const_iterator();
            if (next.get() != last.get()) return true;
            shape_.groups = 0; // The next step ends.
            return false;
        }
        void skip_other_buckets(const_iterator&) {
            while (at_ != const_iterator() && index::bucket(shape_, hash_by(hash_.hash(), at_.get().get())) != bucket_) ++at_;
        }

        const_iterator at_;
        [[no_unique_address]] std::conditional_t<saves_hash, no_hash, hash_copy<Hash>> hash_;
        bucket_shape shape_;
        size_type bucket_ = 0;
    };
    class mutable_local_iterator : public const_local_iterator {
        using base = const_local_iterator;
        using base::base;
        friend class stable_table;
    public:
        using pointer = value*;
        using reference = value&;
        mutable_local_iterator() = default;
        reference operator*() const noexcept { return const_cast<reference>(*this->at_); }
        pointer operator->() const noexcept { return std::addressof(**this); }
        mutable_local_iterator& operator++() { this->advance(); return *this; }
        mutable_local_iterator operator++(int) { mutable_local_iterator old = *this; this->advance(); return old; }
    };
    using local_iterator = std::conditional_t<is_map, mutable_local_iterator, const_local_iterator>;

    size_type bucket_count() const noexcept { return shape_now().buckets; }
    size_type max_bucket_count() const noexcept { return max_size(); }
    size_type bucket(const Key& k) const { return index::bucket(shape_now(), hash_with(hash_, k)); }
    size_type bucket_size(size_type n) const {
        size_type count = 0;
        if (index_.allocated()) each_in_bucket(index_, hash_, shape_now(), n, [&](place_of) { ++count; });
        else for_each([&](place_of e) { count += index::bucket(shape_now(), hash_of(e.get())) == n; });
        return count;
    }
    local_iterator begin(size_type n) { return local_iterator(*this, n); }
    local_iterator end(size_type) { return {}; }
    const_local_iterator begin(size_type n) const { return const_local_iterator(*this, n); }
    const_local_iterator end(size_type) const { return {}; }
    const_local_iterator cbegin(size_type n) const { return begin(n); }
    const_local_iterator cend(size_type) const { return {}; }

    // Never above 1. The standard lets the setter be a hint, and we do not use it.
    float load_factor() const noexcept { return static_cast<float>(size()) / static_cast<float>(bucket_count()); }
    float max_load_factor() const noexcept { return 1.0f; }
    void max_load_factor(float) noexcept {}

    void rehash(size_type buckets) {
        if (buckets > max_size()) ::vibes::detail::fail<std::length_error>("vibes: too many buckets");
        if (!index_.allocated() && buckets <= most_unplaced) return;
        const size_type cells = index::cells_for(std::max(size(), buckets));
        if (cells > index_.cells() || (buckets == 0 && cells < index_.cells())) rebuild(cells);
    }
    // Erasures may have lowered the limit of a table that is large enough.
    void reserve(size_type n) {
        if (n > max_size()) ::vibes::detail::fail<std::length_error>("vibes: too many elements");
        if (!index_.allocated() && n <= most_unplaced) return;
        if (n > index_.limit()) rebuild(std::max(index::cells_for(n), index_.cells()));
    }

private:
    // How many elements to make room for next. As many as there are, unless reserve() has announced more. The
    // first two blocks take 4 and 8, because a loop over a small container spends most of its time between blocks.
    size_type next_block() const noexcept {
        const size_type n = size(), limit = index_.limit();
        if (limit > 2 * n + index::width) return limit;
        return n < 8 ? std::max<size_type>(2 * n, 4) : n;
    }

    // Asked only inside functions, where the types are complete.
    template<class E = element> static constexpr bool busy() { return E::busy; } // Clang 22 rejects a variable template here.

    // A place that is not an element's yet.
    struct vacancy {
        stable_table& table;
        // Adding a quiet element can be a call, for which one register is better than three words in memory.
        std::conditional_t<element::busy, spot, place_of> at;

        explicit vacancy(stable_table& t) : table(t), at(t.arena_.reserve(t.alloc_, [&] { return t.next_block(); })) {}
        ~vacancy() { if constexpr (busy()) if (at.get()) table.vacate(at.packed()); }
        vacancy(const vacancy&) = delete;
    };
    // A constructed element that is not in the set yet.
    struct pending : vacancy {
        template<class... Args>
        pending(stable_table& t, Args&&... args) : vacancy(t) {
            alloc_traits::construct(t.alloc_, std::addressof(this->at.get()->value), std::forward<Args>(args)...);
        }
        ~pending() {
            if (!this->at.get()) return;
            if constexpr (busy()) this->table.drop(std::exchange(this->at, {}).packed());
            else alloc_traits::destroy(this->table.alloc_, std::addressof(this->at.get()->value));
        }
        place_of release() noexcept { return std::exchange(this->at, {}); }
    };

    // While one exists, the container notes changes, and clear() keeps the blocks. They nest.
    class watch {
        stable_table& table_;
        const unsigned before_;
        bool changed_ = false;

    public:
        explicit watch(stable_table& t) noexcept : table_(t), before_(t.index_.state()) { t.index_.set_state(1); }
        watch(const watch&) = delete;
        // Whether something has changed since the last time. The owner's own changes don't count.
        bool changed() noexcept {
            if (!(table_.index_.state() & 2)) [[likely]] return false;
            table_.index_.set_state(1);
            return changed_ = true;
        }
        // The owner changes the container, which others outside of it have to notice.
        void change() noexcept { changed_ = true; }
        ~watch() { table_.index_.set_state(before_ && (changed_ || changed()) ? 3 : before_); }
    };
    bool restless() const noexcept {
        if constexpr (busy()) return index_.state() != 0;
        else return false;
    }
    void note_change() noexcept { if constexpr (busy()) index_.set_state((index_.state() & 1) * 3); }

    std::uint64_t hash_of(const element* e) const noexcept(saves_hash || std::is_nothrow_invocable_v<const Hash&, const Key&>) {
        return hash_by(hash_, e);
    }

    // The element with this key, or a place without one.
    template<class Q>
    place_of look_up(const Q& q) const {
        if (only_keys && standard_text_hash<Hash> && size() < 2) {
            const auto [b, i] = single();
            return b && branch_on(equal_(q, types::key_of(b->at(i)->value))) ? place_of(b->at(i), i) : place_of();
        }
        if (only_keys && standard_text_hash<Hash> ? size() <= most_few : few()) return look_for(q);
        if (size() <= 20 && long_text(q)) return look_by_key(q); // As std does. The hash alone would take longer.
        return look_up(q, hash_with(hash_, q));
    }
#if !defined(__clang__)
    // Among a few texts. In a call of its own, so that the searches in a table keep their registers.
    [[gnu::noinline]] place_of look_among_few(const Key& k) const {
        if (!side_by_side()) [[unlikely]] return look_through_keys(k);
        element* e = arena_.first()->at(0);
        for (std::size_t i = 0, n = size(); i != n; ++i, ++e)
            if (same_text(k, types::key_of(e->value))) return {e, i};
        return {};
    }
#endif
    template<class Q>
    place_of look_up(const Q& q, std::uint64_t h) const {
        const std::size_t pos = search(q, h);
        return pos == npos ? place_of() : *index_.cell(pos);
    }
    // Going through all elements takes less time than using a table, if there are only a few and the table
    // doesn't have their keys side by side. If the hash is needed anyway, a table is used once there is one.
    bool few() const noexcept {
        if constexpr (keeps_keys) return false;
        else if constexpr (!only_keys) return !index_.allocated(); // It has at most most_few elements then.
        else return index_.size() <= most_few && index_.groups() == 1;
    }
    template<class Same>
    place_of look_through(Same same) const {
        for (block* b = arena_.first(); b; b = b->next)
            for (std::uint64_t m = b->live; m; m &= m - 1) {
                const auto i = static_cast<std::size_t>(std::countr_zero(m));
                if (same(*b->at(i))) return {b->at(i), i};
            }
        return {};
    }
    template<class Q>
    place_of look_through_keys(const Q& q) const {
        return look_through([&](const element& x) { return static_cast<bool>(equal_(q, types::key_of(x.value))); });
    }
    template<class Q>
    place_of look_for(const Q& q) const {
        if (!index_.size()) return {};
        if (only_keys) return look_by_key(q);
        return look_for(q, hash_with(hash_, q));
    }
    // The block of the only element and its place there, or no block if there is no element. Usually the place is the
    // first, and guessing so lets the CPU load the element before it has loaded live.
    std::pair<block*, std::size_t> single() const noexcept {
        block* b = arena_.first();
        std::size_t i = 0;
        if (b && !(b->live & 1)) [[unlikely]] i = static_cast<std::size_t>(std::countr_zero(b->live));
        return {b, i};
    }
    // An integer key, while there is no table for it.
    place_of look_at_lone(const Key& k) const {
        const auto [b, i] = single();
        return b && types::key_of(b->at(i)->value) == k ? place_of(b->at(i), i) : place_of();
    }
    // Whether it is that key. Without a branch on the answer, which would be hard to guess.
    bool is_lone(const Key& k) const {
        const auto [b, i] = single();
        return b && types::key_of(b->at(i)->value) == k;
    }
    // The same search in a function of its own, for callers that add elements. They have to stay small, or Clang calls each step.
    // As it writes nothing, a loop that searches can keep the address of the table in a register.
    [[gnu::noinline, gnu::pure]] place_of ask_lone(const Key& k) const { return look_at_lone(k); }
    // Comparing long texts mostly ends at the length or the first bytes. Hashing reads all of them.
    template<class Q>
    static bool long_text([[maybe_unused]] const Q& q) noexcept {
        if constexpr (only_keys && standard_text_hash<Hash>) return q.size() > 128;
        else return false;
    }
    // Whether all elements are in the first places of one block, as they are until something is erased.
    bool side_by_side() const noexcept {
        const block* b = arena_.first();
        return size() < 64 && b && b->live == (std::uint64_t{1} << size()) - 1;
    }
    template<class Q>
    place_of look_by_key(const Q& q) const {
        if (standard_text_hash<Hash> && side_by_side()) [[likely]] {
            element* e = arena_.first()->at(0);
            for (std::size_t i = 0, n = size(); i != n; ++i, ++e)
                if (equal_(q, types::key_of(e->value))) return {e, i};
            return {};
        }
        return look_through_keys(q);
    }
    // The same for a key whose hash is known.
    template<class Q>
    place_of look_for(const Q& q, std::uint64_t h) const {
        if constexpr (saves_hash && (standard_text_hash<Hash> || !only_keys))
            if (side_by_side()) [[likely]] {
                // Which element matches is hard to guess, so all hashes are compared without a branch.
                element* const first = arena_.first()->at(0);
                std::uint64_t same = first->hash == h;
                if constexpr (most_few <= 4) { // Compilers would turn a loop into vector code that never pays.
                    if (size() > 1) same |= std::uint64_t{first[1].hash == h} << 1;
                    if (size() > 2) same |= std::uint64_t{first[2].hash == h} << 2;
                    if (size() > 3) same |= std::uint64_t{first[3].hash == h} << 3;
                } else for (std::size_t i = 1, n = size(); i < n; ++i) same |= std::uint64_t{first[i].hash == h} << i;
                for (; same; same &= same - 1) {
                    const auto i = static_cast<std::size_t>(std::countr_zero(same));
                    if (equal_(types::key_of(first[i].value), q)) [[likely]] return {first + i, i};
                }
                return {};
            }
        return look_through([&](const element& x) {
            if constexpr (saves_hash) return x.hash == h && equal_(types::key_of(x.value), q);
            else return equal_(types::key_of(x.value), q) && hash_of(&x) == h;
        });
    }
    // Looks for a key that is to be added, and sets h if link() will need it.
    place_of look_before_adding(const Key& k, std::uint64_t& h) const {
        if constexpr (keeps_keys) {
            h = hash_with(hash_, k);
            if (!index_.allocated()) [[unlikely]] return look_at_lone(k);
            auto* const p = index_.template lookup_key<true>(h, k);
            return p ? *p : place_of();
        }
        if (!few()) return look_up(k, h = hash_with(hash_, k));
        // The hash of a text is quick, comparing hashes takes no branches, and a new element needs its hash anyway.
        const bool by_key = only_keys && (!standard_text_hash<Hash> || size() < 2 || long_text(k));
        if (by_key) if (const place_of e = look_by_key(k); e.get()) return e;
        if (saves_hash || !by_key || !most_unplaced || index_.allocated()) h = hash_with(hash_, k);
        return by_key ? place_of() : look_for(k, h);
    }
    // The same without a call for the first element. Many maps never get a second one.
    [[gnu::always_inline]] place_of look_before_first(const Key& k, std::uint64_t& h) const {
        if constexpr (!only_keys && saves_hash) {
            // A user hash may insert even into an initially empty table.
            h = hash_with(hash_, k);
            if (empty()) return {};
            return few() ? look_for(k, h) : look_up(k, h);
        } else return look_before_adding(k, h);
    }
    template<class F>
    void for_each(F f) const {
        for (block* b = arena_.first(); b; b = b->next)
            for (std::uint64_t m = b->live; m; m &= m - 1) {
                const auto i = static_cast<std::size_t>(std::countr_zero(m));
                f(place_of(b->at(i), i));
            }
    }
    template<class Q>
    std::size_t search(const Q& q, std::uint64_t h) const {
        return index_.find(h, q, [&](place_of e) {
            // The table has compared only a part of the hashes.
            if constexpr (saves_hash && !only_keys) if (e->hash != h) return false;
            return static_cast<bool>(equal_(types::key_of(e->value), q));
        });
    }
    // Many small maps have one element or none, and are not worth a call.
    template<class It>
    [[gnu::always_inline]] It find_own(const Key& k) const {
        if (empty()) return It();
        // Take the singleton address only after the call to user code.
        const auto h = hash_with(hash_, k);
        if (size() < 2) {
            const auto [b, i] = single();
            if (!b) return It();
            const element& x = *b->at(i);
            return x.hash == h && equal_(types::key_of(x.value), k) ? It(b, i) : It();
        }
        const place_of e = few() ? look_for(k, h) : look_up(k, h);
        return e.get() ? It(e) : It();
    }
    template<class It>
    [[gnu::always_inline]] It find_here(const Key& k) const {
        if constexpr (keeps_keys) return find_number<It>(k);
        else if constexpr (!only_keys && saves_hash) return find_own<It>(k); // Clang would call find_key() for it.
        else return find_key<It>(k);
    }
    template<class It>
    [[gnu::always_inline]] It find_number(const Key& k) const requires(keeps_keys) {
        place_of e;
        if (!index_.allocated()) [[unlikely]] {
            e = ask_lone(k);
            if (!e.get()) return It();
        } else {
            auto* const p = index_.template lookup_key<true>(hash_with(hash_, k), k);
            if (!p) return It();
#if (VIBES_HASH_AVX512 && defined(__GNUC__)) || (VIBES_NARROW == 32 && defined(__clang__))
            // A cell in use is never null. Knowing that, find(k) != end() doesn't wait for it.
            // With AVX2, GCC then guesses in hash joins too, where that loses.
            if (!p->get()) __builtin_unreachable();
#endif
            e = *p;
        }
        return It(e);
    }
#if defined(__clang__)
    // Clang inlines this well by itself, and makes slower code if it is split.
    template<class It>
    It find_key(const Key& k) const {
        if constexpr (!keeps_keys && !only_keys && saves_hash) return find_own<It>(k);
#else
    template<class It>
#if defined(_MSC_VER)
    __forceinline
#else
    [[gnu::always_inline]]
#endif
    It find_key(const Key& k) const {
        if constexpr (!keeps_keys && only_keys && standard_text_hash<Hash>) {
            if (size() < 2) {
                const auto [b, i] = single();
                return b && branch_on(same_text(k, types::key_of(b->at(i)->value))) ? It(b, i) : It();
            }
            const place_of e = size() <= most_few ? look_among_few(k) : look_up(k);
            return e.get() ? It(e) : It();
        } else if constexpr (!keeps_keys && !only_keys && saves_hash) {
            return find_own<It>(k);
        } else {
            return find_other<It>(k);
        }
    }
    template<class It>
#if defined(_MSC_VER)
    __forceinline
#endif
    It find_other(const Key& k) const {
#endif
        if constexpr (keeps_keys) {
            return find_number<It>(k);
        } else {
            if (only_keys && size() < 2) {
                const auto [b, i] = single();
                return b && equal_(k, types::key_of(b->at(i)->value)) ? It(b, i) : It();
            }
            const place_of e = look_up(k);
            return e.get() ? It(e) : It();
        }
    }
    // An element of another container of this type. A text has the same hash there.
    const_iterator find_same(const element& x) const {
        const Key& k = types::key_of(x.value);
        // Two hash functions without any state are the same one, so the hash in x is right here too.
        if constexpr (saves_hash && (standard_text_hash<Hash> || std::is_empty_v<Hash>))
            if (!only_keys || size() > 1) return to(size() <= most_few ? look_for(k, x.hash) : look_up(k, x.hash));
        return find(k);
    }
    static iterator to(place_of e) noexcept { return e.get() ? iterator(e) : iterator(); }
    place_of existing(const Key& k) const {
        const place_of e = find_key<const_iterator>(k).get();
        if (!e.get()) ::vibes::detail::fail<std::out_of_range>("vibes::unordered_map::at");
        return e;
    }
    static iterator writable(const_iterator it) noexcept {
        iterator same;
        same.at_ = it.at_;
        same.block_ = it.block_;
        same.place_ = it.place_;
        return same;
    }
    template<class I>
    static std::pair<I, I> just(I it) noexcept {
        I after = it;
        if (it != I()) ++after;
        return {it, after};
    }
    template<class M>
    static std::pair<iterator, bool> assign(place_of e, M&& m) {
        e->value.second = std::forward<M>(m);
        return {iterator(e), false};
    }

    template<class... Args>
    std::pair<iterator, bool> insert_with(const Key& k, Args&&... args) {
        std::uint64_t h = 0;
        if (const place_of e = look_before_first(k, h); e.get()) return {iterator(e), false};
        if constexpr (!busy() && (quiet<Args> && ...)) { // What add() does. GCC makes slower code from a call.
            pending made(*this, std::forward<Args>(args)...);
            return {link(made, h), true};
        } else return add<false>(h, std::forward<Args>(args)...);
    }
    // For integer keys. Adding is a function of its own, or compilers call both parts where a program adds in many places,
    // and the iterator comes back through memory. GCC doesn't inline the search by itself. Clang does, and if it has to,
    // it makes slower code from it.
    template<class... Args>
#if defined(__GNUC__) && !defined(__clang__)
    [[gnu::always_inline]]
#endif
    std::pair<iterator, bool> insert_with(const Key& k, Args&&... args) requires(keeps_keys) {
        const std::uint64_t h = hash_with(hash_, k);
        if (!index_.allocated()) [[unlikely]] {
            if (const place_of e = ask_lone(k); e.get()) return {iterator(e), false};
        } else if (auto* const p = index_.template lookup_key<true>(h, k)) return {iterator(*p), false};
        return add_number(h, std::forward<Args>(args)...);
    }
    template<class... Args>
    std::pair<iterator, bool> add_number(std::uint64_t h, Args&&... args) {
        if constexpr (!busy() && (quiet<Args> && ...)) { // First the room, then nothing is left that could fail.
            const bool placed = size() < index_.limit() || find_room();
            const place_of at = pending(*this, std::forward<Args>(args)...).release();
            return {link_number(at, h, placed), true};
        } else return add<false>(h, std::forward<Args>(args)...);
    }
    // Adds an element whose key isn't there. Making it can change that, if its types or the
    // arguments aren't quiet. With Assign the element that has the key then takes the value.
    template<bool Assign, class... Args>
    std::pair<iterator, bool> add(std::uint64_t h, Args&&... args) {
        if constexpr (busy()) return add_busy<Assign, true>(h, std::forward<Args>(args)...);
        else if constexpr ((quiet<Args> && ...)) {
            pending made(*this, std::forward<Args>(args)...);
            return {link(made, h), true};
        } else {
            // Only the arguments are the user's, so the value can be moved in when it is done.
            value made(std::forward<Args>(args)...);
            if (const place_of e = look_before_adding(types::key_of(made), h); e.get()) return late<Assign>(e, made);
            return add<Assign>(h, std::move(made));
        }
    }
    template<bool Assign, bool Hashed, class... Args>
    std::pair<iterator, bool> add_busy(std::uint64_t h, Args&&... args) {
        watch w(*this);
        pending made(*this, std::forward<Args>(args)...);
        const Key& k = types::key_of(made.at.get()->value);
        // Whatever ran meanwhile may have added this key, or changed the size of the table.
        const bool ask = w.changed();
        if (!Hashed && !ask) if (const place_of e = look_before_first(k, h); e.get()) return late<Assign>(e, made.at.get()->value);
        if (ask || !has_room()) [[unlikely]] {
            const auto [e, hash] = make_room(k, h, ask);
            if (e.get()) return late<Assign>(e, made.at.get()->value);
            h = hash;
        }
        w.change();
        const spot at = std::exchange(made.at, {});
        if constexpr (saves_hash) at.e->hash = h;
        arena_.commit(at);
        if (most_unplaced && !index_.allocated()) index_.count_one();
        else place(index_, at.packed(), h, types::key_of(at.e->value));
        return {iterator(at), true};
    }
    bool has_room() const noexcept { return size() < (most_unplaced && !index_.allocated() ? most_unplaced : index_.limit()); }
    // The rare cases are kept out of the usual ones, which would grow a lot.
    // Returns the element with this key, if ask is set and there is one now. Otherwise the table then has room for it.
    [[gnu::noinline]] std::pair<place_of, std::uint64_t> make_room(const Key& k, std::uint64_t h, bool ask) {
        struct reminder { // The caller has to hear of changes that were noticed here.
            index& in;
            bool changed = false;
            ~reminder() { if (changed) in.set_state(3); }
        } seen{index_};
        while (true) {
            if (ask) if (const place_of e = look_before_adding(k, h); e.get()) return {e, h};
            if (!has_room()) {
                const bool no_table = most_unplaced && !index_.allocated();
                rebuild(no_table ? std::max(index::cells_for(size() + 1), index::width) : index_.cells_for_one_more());
                if constexpr (!saves_hash) if (no_table) h = hash_with(hash_, k); // Nobody needed it so far.
            }
            if (std_allocator<Allocator> || !(index_.state() & 2)) return {place_of(), h};
            index_.set_state(1); // The allocator may have changed the container.
            ask = seen.changed = true;
        }
    }
    [[gnu::noinline]] void drop(place_of e) noexcept {
        alloc_traits::destroy(alloc_, std::addressof(e->value));
        arena_.give_back(alloc_, spot(e));
    }
    [[gnu::noinline, gnu::cold]] void vacate(place_of e) noexcept { arena_.give_back(alloc_, spot(e)); }
    [[gnu::noinline, gnu::cold]] void clear_restless() noexcept {
        while (!empty()) erase(begin());
    }
    template<bool Assign>
    static std::pair<iterator, bool> late(place_of e, value& made) {
        if constexpr (Assign) if constexpr (std::is_move_assignable_v<typename types::mapped_type>) e->value.second = std::move(made.second);
        return {iterator(e), false};
    }
    iterator insert_kept(node_type& node) {
        want();
        return node ? adopt(lone::look(node), [&] { lone::forget(node); }).first : end();
    }
    // Add an element that has memory of its own, unless its key is here. Calls leave() once
    // nothing can fail any more.
    template<class Leave>
    std::pair<iterator, bool> adopt(value_type* v, Leave leave) {
        if (!arena_.alone()) {
            if (!empty() || restless()) nodes::refuse();
            arena_.release(alloc_);
            arena_.be_alone(nodes_kind::code());
        }
        const Key& k = types::key_of(*v);
        std::uint64_t h = 0;
        while (true) { // The allocator may use the container, so a larger table means asking again.
            if (const place_of e = look_before_adding(k, h); e.get()) return {iterator(e), false};
            const bool no_table = most_unplaced && !index_.allocated();
            if (size() < (no_table ? most_unplaced : index_.limit())) break;
            rebuild(no_table ? std::max(index::cells_for(size() + 1), index::width) : index_.cells_for_one_more());
        }
        leave();
        const place_of e = arena_.take_in(v);
        if constexpr (saves_hash) e->hash = h;
        if (most_unplaced && !index_.allocated()) index_.count_one();
        else place(index_, e, h, k);
        note_change();
        return {iterator(e), true};
    }
    // What another container has and this one doesn't.
    template<class Table>
    void take_new(Table& o) {
        want();
        o.want();
        if (o.empty()) return;
        if (!o.has_lone_elements()) nodes::refuse();
        for (auto it = o.cbegin(); it != o.cend();) {
            const auto at = it++;
            adopt(const_cast<value_type*>(std::addressof(*at)), [&] { o.let_go(at); });
        }
    }
    static void want() noexcept { nodes::want<nodes_kind>(); }
    bool has_lone_elements() const noexcept { return arena_.alone(); }
    void let_go(const_iterator at) noexcept { detach(at.get()); }
    // Take an element out, but leave it as it is.
    void detach(place_of e) noexcept {
        if (most_unplaced && !index_.allocated()) index_.uncount_one();
        else index_.remove(position(e));
        arena_.let_go(e);
        note_change();
    }
    // Nothing can fail once the table has room.
    iterator link(pending& made, std::uint64_t h) { return link_here<false>(made, h); }
    // The same, always inlined. GCC would call it from the loop that copies a table.
    template<bool Copying>
    [[gnu::always_inline]] iterator link_here(pending& made, std::uint64_t h) {
        if constexpr (keeps_keys) {
            const bool placed = size() < index_.limit() || find_room<Copying>();
            return link_now<Copying>(std::exchange(made.at, {}), h, placed);
        } else {
            const bool no_table = !index_.allocated(), unplaced = no_table && size() < most_unplaced, first_table = no_table && !unplaced;
            if (first_table) index_.allocate(alloc_, std::max(index::cells_for(size() + 1), index::width));
            else if (!unplaced && index_.size() >= index_.limit()) [[unlikely]] rebuild(index_.cells_for_one_more());
            const spot at(std::exchange(made.at, {}));
            if constexpr (saves_hash) at.e->hash = h;
            arena_.template commit<Copying>(at);
            if (unplaced) index_.count_one();
            else if (!first_table) place(index_, at.packed(), h, types::key_of(at.e->value));
            else if (index_.groups() == 1) index_.fill([&](auto put) { for_each([&](place_of x) { put(hash_of(x.get()), x); }); });
            else for_each([&](place_of x) { place(index_, x, hash_of(x.get()), types::key_of(x->value)); });
            note_change();
            return iterator(at);
        }
    }
    // An integer key that has its place in the table, or is the only one and needs none.
    template<bool Copying>
    [[gnu::always_inline]] iterator link_now(place_of made, std::uint64_t h, bool placed) {
        const spot at(made);
        if constexpr (saves_hash) at.e->hash = h; // A hash function that may throw.
        arena_.template commit<Copying>(at);
        if (placed) [[likely]] place(index_, at.packed(), h, types::key_of(at.e->value));
        else index_.count_one();
        note_change();
        return iterator(at);
    }
    // A function of its own, because Clang inlines two of middle size but not a large one.
    iterator link_number(place_of made, std::uint64_t h, bool placed) noexcept { return link_now<false>(made, h, placed); }
    // For an integer key when the table is full, or there is none yet. Returns whether the key goes into the table.
    template<bool Copying = false>
    [[gnu::noinline]] bool find_room() {
        if (Copying || index_.allocated()) rebuild(index_.cells_for_one_more()); // take_elements() has made a table.
        else if (empty()) return false;
        else place_lone();
        return true;
    }
    // The second integer key gets the first table, and the one that is there goes into it.
    [[gnu::noinline]] void place_lone() {
        const auto [b, i] = single();
        const place_of e(b->at(i), i);
        index_.allocate(alloc_, index::width);
        place(index_, e, hash_of(e.get()), types::key_of(e->value));
    }
    static void place(index& in, place_of e, std::uint64_t h, const Key& k) noexcept {
        in.place(h, k, e);
    }
    void remove(block* b, std::size_t i) noexcept {
        const spot at(b, i);
        if (most_unplaced && !index_.allocated()) return remove_unplaced(at);
        const place_of e = at.packed();
        unlink(position(e), e);
    }
    [[gnu::always_inline]] std::size_t position(place_of e) const noexcept {
        return index_.find(hash_of(e.get()), types::key_of(e->value), [e](place_of c) { return c == e; });
    }
    [[gnu::always_inline]] void remove_unplaced(const spot& at) noexcept {
        index_.uncount_one();
        destroy_element(at);
    }
    void unlink(std::size_t pos, place_of e) noexcept {
        index_.remove(pos);
        destroy_element(spot(e));
    }
    // It is no longer in the table.
    void destroy_element(const spot& at) noexcept {
        if constexpr (busy()) {
            const unsigned before = index_.state();
            index_.set_state(1);
            arena_.unlist(at);
            alloc_traits::destroy(alloc_, std::addressof(at.e->value));
            arena_.give_back(alloc_, at);
            index_.set_state(before ? 3 : 0); // Others have to notice this change.
        } else {
            alloc_traits::destroy(alloc_, std::addressof(at.e->value));
            arena_.remove(alloc_, at);
        }
    }

    // The elements stay where they are. The old table survives an exception.
    void rebuild(std::size_t cells) {
        struct owner {
            index table;
            const Allocator& alloc;
            ~owner() { table.release(alloc); }
        } fresh{{}, alloc_};
        fresh.table.allocate(alloc_, cells);
        if constexpr (busy()) {
            // The allocator could have changed the container. Whoever called this then asks again.
            if (cells < index::cells_for(size())) return;
            fresh.table.set_state(index_.state());
        }
        if constexpr (keeps_keys) {
            if (!index_.allocated()) for_each([&](place_of e) { place(fresh.table, e, hash_of(e.get()), types::key_of(e->value)); });
            else index_.for_each([&](std::size_t pos) {
                const Key& k = index_.key(pos);
                fresh.table.place_here(hash_with(hash_, k), k, *index_.cell(pos));
            });
        } else if (most_unplaced && !index_.allocated() && fresh.table.groups() == 1) {
            // The first few elements get their table. No key is there yet, so nothing has to be searched.
            fresh.table.fill([&](auto put) { for_each([&](place_of e) { put(hash_of(e.get()), e); }); });
        } else {
            for_each_hashed(fresh.table, [&](place_of e, std::uint64_t h) { place(fresh.table, e, h, types::key_of(e->value)); });
        }
        std::swap(index_, fresh.table);
        follower::rebuilt(fresh.table, index_);
        if constexpr (busy()) note_change();
    }

    // f(place, hash) for every element, a block at a time. Its order has
    // nothing to do with the order of the groups in to, so f would wait for a
    // cache miss each time if they were not requested beforehand.
    template<class F>
    void for_each_hashed(const index& to, F f) const {
        for (block* b = arena_.first(); b; b = b->next) {
            std::uint64_t hashes[64];
            for (std::uint64_t m = b->live; m; m &= m - 1) {
                const int i = std::countr_zero(m);
                hashes[i] = hash_of(b->at(static_cast<std::size_t>(i)));
                to.prefetch_home(hashes[i]);
            }
            for (std::uint64_t m = b->live; m; m &= m - 1) {
                const auto i = static_cast<std::size_t>(std::countr_zero(m));
                f(place_of(b->at(i), i), hashes[i]);
            }
        }
    }

    void copy_elements(const stable_table& o) {
        if constexpr (!busy()) if (copy_as_it_is(o) || copy_blocks(o)) return;
        copy_in_order(o);
    }
    void copy_in_order(const stable_table& o) {
        take_elements(o, [](const value_type& v) -> const value_type& { return v; });
    }
    static std::size_t width(const block* b) noexcept { return static_cast<std::size_t>(std::bit_width(b->live)); }
    // Copy up to 64 elements. Try the live slots on assignment before
    // combining the source blocks into a single destination block.
    // Uses the memory that is here if it fits. Returns false, and has done nothing, if this is no such case.
    [[gnu::noinline]] bool copy_as_it_is(const stable_table& o) {
        if (o.size() > arena_.most_in_block() || nodes::wanted_code<nodes_kind>() || arena_.alone() || o.arena_.alone()) return false;
        const block* const first = o.arena_.first();
        if (!first) return false;
        if (size() == o.size() && index_.cells() <= 8 * size() + 64) {
            if constexpr (plain_copies()) {
                if (!index_.allocated() && !first->next && first->live == arena_.first()->live) {
                    replace_block(arena_.first(), o.arena_.first());
                    return true;
                }
            }
            if (refill(o)) return true;
        }
        std::size_t places = width(first);
        for (const block* b = first->next; b; b = b->next) if ((places += width(b)) > arena_.most_in_block()) return false;
        if (places > 2 * o.size() + 4) return false;
        if (o.index_.groups() > 1 && o.index_.cells() > 2 * index::cells_for(o.size())) return false;

        block* to = arena_.only(places);
        std::uint64_t old = 0; // Elements that are still there.
        if (assigns() && to) old = to->live;
        else destroy_values();
        if (to) arena_ = arena<element, lone, nodes_kind>();
        else if (arena_.has_memory()) arena_.release(alloc_);
        struct guard { // If something throws, the table is left without elements and memory.
            stable_table* t;
            block* to;
            std::uint64_t made;
            ~guard() { if (t) [[unlikely]] t->drop_copies(to, made); }
        } now{this, to, old};
        // The table first, as when elements are inserted. The other way round, glibc takes up to 1.8 times as long to
        // free small copies.
        if (index_.cells() != o.index_.cells()) {
            index_.release(alloc_);
            if (o.index_.allocated()) index_.allocate_unset(alloc_, o.index_.cells());
        }
        if (!to) now.to = to = arena_.make_block(alloc_, std::min(arena_.most_in_block(), std::max<std::size_t>(places, 4)));
        std::uint64_t live = 0;
        if constexpr (plain_copies()) {
            const auto copy = [&](const block* from, std::size_t at, std::size_t n) {
                std::memcpy(static_cast<void*>(to->at(at)), const_cast<block*>(from)->at(0), n * sizeof(element));
                live |= from->live << at;
            };
            if (sizeof(element) <= 16 && places <= 4 && !first->next && first->full & to->full & 8) copy(first, 0, 4); // Without a call.
            else {
                std::size_t at = 0;
                for (const block* b = first; b; at += width(b), b = b->next) copy(b, at, width(b));
            }
        } else {
            std::size_t at = 0;
            for (const block* b = first; b; at += width(b), b = b->next) for (std::uint64_t m = b->live; m; m &= m - 1) {
                const auto i = static_cast<std::size_t>(std::countr_zero(m));
                const element& x = *const_cast<block*>(b)->at(i);
                const std::uint64_t bit = std::uint64_t{1} << (at + i);
                live |= bit;
                if constexpr (assigns()) if (old & bit) {
                    element& e = *to->at(at + i);
                    if constexpr (saves_hash) e.hash = x.hash;
                    e.value = x.value;
                    continue;
                }
                element* const e = ::new (static_cast<void*>(to->at(at + i))) element;
                if constexpr (saves_hash) e->hash = x.hash;
                alloc_traits::construct(alloc_, std::addressof(e->value), std::as_const(x.value));
                now.made |= bit;
            }
            if constexpr (assigns()) destroy_in(to, old & ~live);
        }
        now.t = nullptr;
        arena_.use_only(to, live);
        copy_index(o);
        return true;
    }
    void copy_index(const stable_table& o) noexcept {
        block* const first = o.arena_.first();
        block* const to = arena_.first();
        if (!index_.allocated()) index_.count_as(o.size());
        else if (!first->next) {
            const auto way = place_of::between(first->at(0), to->at(0), 0);
            index_.copy_places(o.index_, [way](place_of e) { return e.moved(way); });
        } else copy_joined(o, to);
    }
    // Whether elements that are still in the memory for a copy take the new values. Functions, because a value may be a class that holds this table.
    static constexpr bool assigns() noexcept { return keeps_memory<value_type>; }
    static constexpr bool plain_copies() noexcept { return std::is_trivially_copy_constructible_v<value_type> && std::is_trivially_destructible_v<value_type>; }
    // The values of a block, from a place in another block on. That one has the elements old. All that are there go in made, the new ones in live.
    // copy_as_it_is has the same loop in place: GCC made small copies up to 18% slower when they shared this one.
    void copy_values(const block* from, block* to, std::size_t at, [[maybe_unused]] std::uint64_t old, std::uint64_t& made, std::uint64_t& live) {
        for (std::uint64_t m = from->live; m; m &= m - 1) {
            const auto i = static_cast<std::size_t>(std::countr_zero(m));
            const element& x = *const_cast<block*>(from)->at(i);
            const std::uint64_t bit = std::uint64_t{1} << (at + i);
            live |= bit;
            if constexpr (assigns()) if (old & bit) {
                element& e = *to->at(at + i);
                if constexpr (saves_hash) e.hash = x.hash;
                e.value = x.value;
                continue;
            }
            element* const e = ::new (static_cast<void*>(to->at(at + i))) element;
            if constexpr (saves_hash) e->hash = x.hash;
            alloc_traits::construct(alloc_, std::addressof(e->value), std::as_const(x.value));
            made |= bit;
        }
    }
    void replace(place_of to, const element& from) {
        if constexpr (saves_hash) to->hash = from.hash;
        if constexpr (assigns()) assign_in_place(to->value, from.value);
        else {
            auto* const value = std::addressof(to->value);
            alloc_traits::destroy(alloc_, value);
            VIBES_TRY { alloc_traits::construct(alloc_, value, from.value); }
            VIBES_CATCH(...) {
                // All values except this one are still alive.
                arena_.remove(alloc_, spot(to));
                VIBES_THROW_AGAIN;
            }
        }
    }
    bool matching_blocks(const stable_table& o) const noexcept {
        if (index_.cells() != o.index_.cells()) return false;
        const block* to = arena_.first();
        for (const block* b = o.arena_.first(); b; b = b->next, to = to->next)
            if (!to || b->live != to->live) return false;
        // The sizes match and every listed block has at least one live slot.
        return true;
    }
    // With equal live masks the headers and both block lists can stay as they are.
    void replace_block(block* to, block* from) {
        const auto copy = [&](std::size_t i) { replace(place_of(to->at(i), i), *from->at(i)); };
        if (from->live & (from->live + 1)) {
            for (auto m = from->live; m; m &= m - 1) copy(static_cast<std::size_t>(std::countr_zero(m)));
        } else {
            const auto n = static_cast<std::size_t>(std::popcount(from->live));
            if constexpr (plain_copies() && std::is_copy_constructible_v<element>)
                std::uninitialized_copy_n(static_cast<const element*>(from->at(0)), n, to->at(0));
            else for (std::size_t i = 0; i != n; ++i) copy(i);
        }
    }
    std::size_t slots_in_use() const noexcept {
        std::size_t slots = 0;
        for (auto* b = arena_.first(); b; b = b->next)
            slots += static_cast<std::size_t>(std::popcount(b->full));
        return slots;
    }
    [[gnu::noinline]] block* smallest_block() const noexcept {
        block* fit = nullptr;
        for (auto* b = arena_.first(); b; b = b->next)
            if ((b->full >> (size() - 1)) && (!fit || b->full < fit->full)) fit = b;
        return fit;
    }
    // Erasing most entries and shrinking the index can leave a
    // handful of elements spread over many nearly empty blocks.
    [[gnu::noinline]] bool pack_in(const stable_table& o, block* keep) {
        destroy_values();
        arena_.release_but_one(alloc_, keep);
        index_.forget_all();
        VIBES_TRY { copy_in_order(o); }
        VIBES_CATCH(...) {
            destroy_rest();
            VIBES_THROW_AGAIN;
        }
        return true;
    }
    // Fill the slots in iteration order. When the blocks differ the index
    // needs rebuilding, so the hashes must be saved or known to the library.
    bool refill(const stable_table& o) {
        if (arena_.first()->next) {
            const std::size_t slots = slots_in_use();
            if constexpr (only_keys || saves_hash) {
                if (slots > size() * 2 + 8)
                    if (block* keep = smallest_block()) return pack_in(o, keep);
            }
            if (slots > size() * 4 + 32) return false;
        }
        const bool same = matching_blocks(o);
        if (!same && !only_keys && !saves_hash) return false;
        arena_.discard_unused(alloc_);
        VIBES_TRY {
            if (same) replace_matching(o);
            else {
                auto to = begin();
                o.for_each([&](place_of from) { replace(to.get(), *from.get()); ++to; });
            }
        } VIBES_CATCH(...) {
            destroy_rest();
            VIBES_THROW_AGAIN;
        }
        if (index_.allocated() && (keeps_keys || saves_hash) && index_.groups() == 1) {
            index_.refresh_group([&](place_of e) {
                if constexpr (keeps_keys) return types::key_of(e->value);
                else return hash_of(e.get());
            });
        } else if (same || !index_.allocated()) copy_index(o);
        else {
            index_.forget_all();
            for_each([&](place_of e) { index_.place_here(o.hash_of(e.get()), types::key_of(e->value), e); });
        }
        return true;
    }
    // Finds the way for each block of a table that is copied.
    class ways {
        struct entry { const block* from; typename place_of::way way; };
        entry here_[128];
        entry* at_ = here_;
        int shift_ = 64 - 7;

    public:
        explicit ways(std::size_t blocks) {
            const std::size_t n = std::max<std::size_t>(std::bit_ceil(4 * blocks), 8);
            shift_ = 64 - std::countr_zero(n);
            if (n > std::size(here_)) at_ = static_cast<entry*>(::operator new(n * sizeof(entry)));
            for (std::size_t i = 0; i < n; ++i) ::new (static_cast<void*>(at_ + i)) entry{nullptr, {}};
        }
        ways(const ways&) = delete;
        ~ways() { if (at_ != here_) ::operator delete(at_); }
        entry& operator[](const block* b) noexcept {
            const std::size_t mask = (std::size_t{1} << (64 - shift_)) - 1;
            const std::uint64_t at = reinterpret_cast<std::uintptr_t>(b); // Often at equal distances, which need more than the multiplication.
            std::size_t i = static_cast<std::size_t>((at ^ at >> 9) * 0x9e3779b97f4a7c15u >> shift_);
            while (at_[i].from && at_[i].from != b) i = (i + 1) & mask;
            return at_[i];
        }
    };
    // In a larger table the index needs a translation for each block.
    void replace_matching(const stable_table& o, ways* to_new = nullptr) {
        block* to = arena_.first();
        for (block* b = o.arena_.first(); b; b = b->next, to = to->next) {
            replace_block(to, b);
            if (to_new) (*to_new)[b] = {b, place_of::between(b->at(0), to->at(0), 0)};
        }
    }
    // The same for more elements. Each block of the copy takes as many of the other table's as fit.
    [[gnu::noinline]] bool copy_blocks(const stable_table& o) {
        if (nodes::wanted_code<nodes_kind>() || arena_.alone() || o.arena_.alone()) return false;
        // A table that lost many elements is copied one by one, or the copy would take as much memory as the table does.
        // Next to larger elements an index twice as large doesn't matter much.
        constexpr std::size_t most_cells = sizeof(element) >= 32 ? 2 : 1;
        if (o.empty() || !o.index_.allocated() || o.index_.cells() > most_cells * index::cells_for(o.size())) return false;
        std::size_t blocks = 0, places = 0;
        for (const block* b = o.arena_.first(); b; b = b->next) ++blocks, places += width(b);
        if (places > o.size() + o.size() / 4) return false;
        ways to_new(blocks); // If that throws, nothing has changed yet.
        if (size() == o.size() && matching_blocks(o) && slots_in_use() <= size() * 4 + 32) {
            arena_.discard_unused(alloc_);
            VIBES_TRY { replace_matching(o, &to_new); }
            VIBES_CATCH(...) {
                destroy_rest();
                VIBES_THROW_AGAIN;
            }
            index_.copy_places(o.index_, [&](place_of e) { return e.moved(to_new[block::of(e)].way); });
            return true;
        }
        if constexpr (!assigns()) destroy_values();
        struct rest { // Blocks that were here and aren't used again yet.
            stable_table& t;
            block* b;
            void drop() noexcept {
                block* const gone = std::exchange(b, b->next);
                if constexpr (assigns()) t.destroy_in(gone, gone->live);
                t.arena_.give_back_block(t.alloc_, gone);
            }
            ~rest() { while (b) drop(); }
        } have{*this, arena_.take_blocks(alloc_)};
        struct guard { // If something throws, the table is left without elements and memory.
            stable_table* t;
            ~guard() { if (t) [[unlikely]] t->destroy_rest(); }
        } now{this};
        if (index_.cells() != o.index_.cells()) {
            index_.release(alloc_);
            index_.allocate_unset(alloc_, o.index_.cells());
        }
        for (const block* b = o.arena_.first(); b;) {
            std::size_t n = width(b);
            const block* end = b->next;
            for (; end && n + width(end) <= arena_.most_in_block(); end = end->next) n += width(end);
            while (have.b && !(have.b->full >> (n - 1))) have.drop();
            block* const to = have.b ? std::exchange(have.b, have.b->next) : arena_.make_block(alloc_, arena_.most_in_block());
            const std::uint64_t old = assigns() ? to->live : 0;
            to->live = old; // While it is filled, the elements that it has.
            arena_.add_last(to);
            std::uint64_t live = 0;
            for (std::size_t at = 0; b != end; at += width(b), b = b->next) {
                if constexpr (plain_copies()) {
                    std::memcpy(static_cast<void*>(to->at(at)), const_cast<block*>(b)->at(0), width(b) * sizeof(element));
                    live |= b->live << at;
                } else copy_values(b, to, at, old, to->live, live);
                to_new[b] = {b, place_of::between(const_cast<block*>(b)->at(0), to->at(at), at)};
            }
            if constexpr (assigns()) destroy_in(to, old & ~live);
            to->live = live;
        }
        now.t = nullptr;
        arena_.open_all();
        index_.copy_places(o.index_, [&](place_of e) { return e.moved(to_new[block::of(e)].way); });
        return true;
    }
    // The source blocks are either joined in one destination block or copied one for one.
    void copy_joined(const stable_table& o, block* to) noexcept {
        const block* from[64];
        typename place_of::way way[64];
        std::size_t n = 0, at = 0;
        for (const block* b = o.arena_.first(); b; b = b->next) {
            from[n] = b;
            way[n++] = place_of::between(const_cast<block*>(b)->at(0), to->at(at), at);
            if (to->next) to = to->next;
            else at += width(b);
        }
        // Which of many an element is in can't be guessed, so all are compared. Their number is fixed for the compiler.
        constexpr std::size_t few = 8;
        if (n == 2) {
            index_.copy_places(o.index_, [&](place_of e) {
                return e.moved(block::of(e) == from[0] ? way[0] : way[1]);
            });
            return;
        }
        for (std::size_t i = n; i < few; ++i) from[i] = nullptr, way[i] = {};
        if (n <= 4) index_.copy_places(o.index_, [&](place_of e) {
            const block* const b = block::of(e);
            auto w = way[0];
            for (std::size_t i = 1; i < 4; ++i) if (b == from[i]) w = way[i];
            return e.moved(w);
        });
        else if (n <= few) index_.copy_places(o.index_, [&](place_of e) {
            const block* const b = block::of(e);
            std::size_t p = 0;
            for (std::size_t i = 1; i < few; ++i) p |= from[i] == b ? i : 0;
            return e.moved(way[p]);
        });
        else index_.copy_places(o.index_, [&](place_of e) {
            const block* const b = block::of(e);
            std::size_t p = 0;
            while (from[p] != b) ++p;
            return e.moved(way[p]);
        });
    }
    [[gnu::noinline, gnu::cold]] void drop_copies(block* to, std::uint64_t made) noexcept {
        destroy_in(to, made);
        if (to) arena_.give_back_block(alloc_, to);
        index_.release(alloc_);
    }
    void move_elements(stable_table& o) {
        take_elements(o, [](const value_type& v) -> value_type&& { return std::move(const_cast<value_type&>(v)); });
        o.clear();
    }
    template<class Pass>
    void take_lone(const stable_table& o, Pass pass) {
        o.for_each([&](place_of e) { // At most one.
            pending made(*this, pass(e->value));
            link(made, hash_of(e.get()));
        });
    }
    template<class Pass>
    void take_elements(const stable_table& o, Pass pass) {
        if constexpr (busy()) {
            if constexpr (keeps_keys) if (!index_.allocated() && o.size() <= most_unplaced) return take_lone(o, pass);
            reserve(o.size());
        } else if (index_.allocated()) reserve(o.size());
        else if (o.size() > most_unplaced) index_.allocate(alloc_, index::cells_for(o.size())); // Without the copies that rebuild() makes.
        else if constexpr (keeps_keys) return take_lone(o, pass);
        o.for_each_hashed(index_, [&](place_of e, std::uint64_t h) {
            pending made(*this, pass(e->value));
            link_here<true>(made, h);
        });
    }

    bool same_alloc(const stable_table& o) const noexcept {
        if constexpr (alloc_traits::is_always_equal::value) return true;
        else return alloc_ == o.alloc_;
    }
    void steal(stable_table& o) noexcept {
        arena_ = std::exchange(o.arena_, {});
        index_.steal(o.index_);
    }
    void destroy_values() noexcept {
        constexpr bool by_allocator = requires(Allocator& a, value_type* v) { a.destroy(v); };
        if constexpr (!std::is_trivially_destructible_v<value_type> || by_allocator) {
            for (block* b = arena_.first(); b; b = b->next) destroy_in(b, b->live);
        }
    }
    void destroy_in(block* b, std::uint64_t which) noexcept {
        for (; which; which &= which - 1) alloc_traits::destroy(alloc_, std::addressof(b->at(static_cast<std::size_t>(std::countr_zero(which)))->value));
    }
    // Before a copy of o. Keeps memory that it can use, unless it is far too much.
    void empty_out(const stable_table& o) noexcept {
        destroy_values();
        arena_.release_but_one(alloc_, arena_.first());
        if (!o.index_.allocated() || index_.cells() > 8 * o.size() + 64) index_.release(alloc_);
        else index_.forget_all();
    }
    // A call, so that the destructor of an empty map is small enough to inline.
    [[gnu::noinline]] void destroy_rest() noexcept { destroy(); }
    void destroy() noexcept { destroy_here(); }
    [[gnu::always_inline]] void destroy_here() noexcept {
        destroy_values();
        arena_.release(alloc_);
        index_.release(alloc_);
    }

    arena<element, lone, nodes_kind> arena_;
    index index_;
    // Values even for types whose default constructor does nothing, such as pointers to functions.
    [[no_unique_address]] Hash hash_ = Hash();
    [[no_unique_address]] Equal equal_ = Equal();
    [[no_unique_address]] Allocator alloc_ = Allocator();
};

template<class T, class Pred>
std::size_t erase_where(T& t, Pred& pred) {
    const std::size_t before = t.size();
    for (auto it = t.begin(); it != t.end();) {
        if (pred(*it)) it = t.erase(it);
        else ++it;
    }
    return before - t.size();
}

} // namespace detail::hashing

// std::unordered_set and std::unordered_map as of C++23. If a program uses extract,
// merge or node handles, the tables of that type allocate every element by itself,
// as std does (detail/nodes.hpp).
//
// References, pointers and iterators stay valid until their element is erased.
// Unlike in std, that includes iterators across a rehash. Local iterators
// survive every insertion too, but not a rehash(0) that makes the table smaller.
// Iteration follows the arena, which is insertion order until something is erased.
// unordered_multiset and unordered_multimap are in detail/multi_table.hpp.
//
// Elements may use the table they are in from their constructors, copies and destructors,
// except while it is being cleared or assigned to. std::unordered_map only allows some
// of this: libstdc++'s try_emplace and operator[] lose elements if the table grows meanwhile.
// Hash functions and comparisons must not change the table. While an element is being made or
// erased, nothing may swap the table, move it away or move elements into it, but m = map() works.
template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>, class Allocator = std::allocator<Key>>
class unordered_set : public detail::hashing::stable_table<Key, void, Hash, Equal, Allocator> {
    using core = detail::hashing::stable_table<Key, void, Hash, Equal, Allocator>;

public:
    using core::core;
    unordered_set() = default;
    unordered_set(std::initializer_list<typename core::value_type> values) : core(values) {} // GCC 12 deduces nothing from a list without it.
    unordered_set(const unordered_set&) = default;
    unordered_set(unordered_set&&) = default;
    unordered_set(const unordered_set& o, const std::type_identity_t<Allocator>& alloc) : core(o, alloc) {}
    unordered_set(unordered_set&& o, const std::type_identity_t<Allocator>& alloc) noexcept(std::is_nothrow_constructible_v<core, core, const Allocator&>) : core(std::move(o), alloc) {}
    unordered_set& operator=(const unordered_set&) = default;
    unordered_set& operator=(unordered_set&&) = default;
    unordered_set& operator=(std::initializer_list<typename core::value_type> values) {
        core::operator=(values);
        return *this;
    }

    void swap(unordered_set& o) noexcept(noexcept(std::declval<core&>().swap(o))) { core::swap(o); }
    friend void swap(unordered_set& a, unordered_set& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<detail::guides::iterator I, detail::guides::hash H = std::hash<detail::guides::element_t<I>>, detail::guides::not_allocator E = std::equal_to<detail::guides::element_t<I>>, detail::guides::allocator A = std::allocator<detail::guides::element_t<I>>>
unordered_set(I, I, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_set<detail::guides::element_t<I>, H, E, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
unordered_set(I, I, std::size_t, A) -> unordered_set<detail::guides::element_t<I>, std::hash<detail::guides::element_t<I>>, std::equal_to<detail::guides::element_t<I>>, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
unordered_set(I, I, A) -> unordered_set<detail::guides::element_t<I>, std::hash<detail::guides::element_t<I>>, std::equal_to<detail::guides::element_t<I>>, A>;
template<detail::guides::iterator I, detail::guides::hash H, detail::guides::allocator A>
unordered_set(I, I, std::size_t, H, A) -> unordered_set<detail::guides::element_t<I>, H, std::equal_to<detail::guides::element_t<I>>, A>;
template<class K, detail::guides::hash H = std::hash<K>, detail::guides::not_allocator E = std::equal_to<K>, detail::guides::allocator A = std::allocator<K>>
unordered_set(std::initializer_list<K>, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_set<K, H, E, A>;
template<class K, detail::guides::allocator A>
unordered_set(std::initializer_list<K>, std::size_t, A) -> unordered_set<K, std::hash<K>, std::equal_to<K>, A>;
template<class K, detail::guides::allocator A>
unordered_set(std::initializer_list<K>, A) -> unordered_set<K, std::hash<K>, std::equal_to<K>, A>;
template<class K, detail::guides::hash H, detail::guides::allocator A>
unordered_set(std::initializer_list<K>, std::size_t, H, A) -> unordered_set<K, H, std::equal_to<K>, A>;
#if VIBES_CPP23_RANGES
template<std::ranges::input_range R, detail::guides::hash H = std::hash<std::ranges::range_value_t<R>>, detail::guides::not_allocator E = std::equal_to<std::ranges::range_value_t<R>>, detail::guides::allocator A = std::allocator<std::ranges::range_value_t<R>>>
unordered_set(std::from_range_t, R&&, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_set<std::ranges::range_value_t<R>, H, E, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
unordered_set(std::from_range_t, R&&, std::size_t, A) -> unordered_set<std::ranges::range_value_t<R>, std::hash<std::ranges::range_value_t<R>>, std::equal_to<std::ranges::range_value_t<R>>, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
unordered_set(std::from_range_t, R&&, A) -> unordered_set<std::ranges::range_value_t<R>, std::hash<std::ranges::range_value_t<R>>, std::equal_to<std::ranges::range_value_t<R>>, A>;
template<std::ranges::input_range R, detail::guides::hash H, detail::guides::allocator A>
unordered_set(std::from_range_t, R&&, std::size_t, H, A) -> unordered_set<std::ranges::range_value_t<R>, H, std::equal_to<std::ranges::range_value_t<R>>, A>;
#endif

template<class Key, class Mapped, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>, class Allocator = std::allocator<std::pair<const Key, Mapped>>>
class unordered_map : public detail::hashing::stable_table<Key, Mapped, Hash, Equal, Allocator> {
    using core = detail::hashing::stable_table<Key, Mapped, Hash, Equal, Allocator>;

public:
    using core::core;
    unordered_map() = default;
    unordered_map(std::initializer_list<typename core::value_type> values) : core(values) {} // GCC 12 deduces nothing from a list without it.
    unordered_map(const unordered_map&) = default;
    unordered_map(unordered_map&&) = default;
    unordered_map(const unordered_map& o, const std::type_identity_t<Allocator>& alloc) : core(o, alloc) {}
    unordered_map(unordered_map&& o, const std::type_identity_t<Allocator>& alloc) noexcept(std::is_nothrow_constructible_v<core, core, const Allocator&>) : core(std::move(o), alloc) {}
    unordered_map& operator=(const unordered_map&) = default;
    unordered_map& operator=(unordered_map&&) = default;
    unordered_map& operator=(std::initializer_list<typename core::value_type> values) {
        core::operator=(values);
        return *this;
    }

    void swap(unordered_map& o) noexcept(noexcept(std::declval<core&>().swap(o))) { core::swap(o); }
    friend void swap(unordered_map& a, unordered_map& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<detail::guides::iterator I, detail::guides::hash H = std::hash<detail::guides::key_of<I>>, detail::guides::not_allocator E = std::equal_to<detail::guides::key_of<I>>, detail::guides::allocator A = std::allocator<detail::guides::pair_of<I>>>
unordered_map(I, I, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_map<detail::guides::key_of<I>, detail::guides::mapped_of<I>, H, E, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
unordered_map(I, I, std::size_t, A) -> unordered_map<detail::guides::key_of<I>, detail::guides::mapped_of<I>, std::hash<detail::guides::key_of<I>>, std::equal_to<detail::guides::key_of<I>>, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
unordered_map(I, I, A) -> unordered_map<detail::guides::key_of<I>, detail::guides::mapped_of<I>, std::hash<detail::guides::key_of<I>>, std::equal_to<detail::guides::key_of<I>>, A>;
template<detail::guides::iterator I, detail::guides::hash H, detail::guides::allocator A>
unordered_map(I, I, std::size_t, H, A) -> unordered_map<detail::guides::key_of<I>, detail::guides::mapped_of<I>, H, std::equal_to<detail::guides::key_of<I>>, A>;
template<class K, class T, detail::guides::hash H = std::hash<std::remove_const_t<K>>, detail::guides::not_allocator E = std::equal_to<std::remove_const_t<K>>, detail::guides::allocator A = std::allocator<std::pair<const K, T>>>
unordered_map(std::initializer_list<std::pair<K, T>>, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_map<std::remove_const_t<K>, T, H, E, A>;
template<class K, class T, detail::guides::allocator A>
unordered_map(std::initializer_list<std::pair<K, T>>, std::size_t, A) -> unordered_map<std::remove_const_t<K>, T, std::hash<std::remove_const_t<K>>, std::equal_to<std::remove_const_t<K>>, A>;
template<class K, class T, detail::guides::allocator A>
unordered_map(std::initializer_list<std::pair<K, T>>, A) -> unordered_map<std::remove_const_t<K>, T, std::hash<std::remove_const_t<K>>, std::equal_to<std::remove_const_t<K>>, A>;
template<class K, class T, detail::guides::hash H, detail::guides::allocator A>
unordered_map(std::initializer_list<std::pair<K, T>>, std::size_t, H, A) -> unordered_map<std::remove_const_t<K>, T, H, std::equal_to<std::remove_const_t<K>>, A>;
#if VIBES_CPP23_RANGES
template<std::ranges::input_range R, detail::guides::hash H = std::hash<detail::guides::range_key<R>>, detail::guides::not_allocator E = std::equal_to<detail::guides::range_key<R>>, detail::guides::allocator A = std::allocator<detail::guides::range_pair<R>>>
unordered_map(std::from_range_t, R&&, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_map<detail::guides::range_key<R>, detail::guides::range_mapped<R>, H, E, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
unordered_map(std::from_range_t, R&&, std::size_t, A) -> unordered_map<detail::guides::range_key<R>, detail::guides::range_mapped<R>, std::hash<detail::guides::range_key<R>>, std::equal_to<detail::guides::range_key<R>>, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
unordered_map(std::from_range_t, R&&, A) -> unordered_map<detail::guides::range_key<R>, detail::guides::range_mapped<R>, std::hash<detail::guides::range_key<R>>, std::equal_to<detail::guides::range_key<R>>, A>;
template<std::ranges::input_range R, detail::guides::hash H, detail::guides::allocator A>
unordered_map(std::from_range_t, R&&, std::size_t, H, A) -> unordered_map<detail::guides::range_key<R>, detail::guides::range_mapped<R>, H, std::equal_to<detail::guides::range_key<R>>, A>;
#endif

template<class K, class H, class E, class A, class P>
std::size_t erase_if(unordered_set<K, H, E, A>& s, P pred) { return detail::hashing::erase_where(s, pred); }
template<class K, class T, class H, class E, class A, class P>
std::size_t erase_if(unordered_map<K, T, H, E, A>& m, P pred) { return detail::hashing::erase_where(m, pred); }

namespace pmr {
template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using unordered_set = vibes::unordered_set<Key, Hash, Equal, std::pmr::polymorphic_allocator<Key>>;
template<class Key, class Mapped, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using unordered_map = vibes::unordered_map<Key, Mapped, Hash, Equal, std::pmr::polymorphic_allocator<std::pair<const Key, Mapped>>>;
} // namespace pmr

} // namespace vibes

#include "detail/multi_table.hpp"
