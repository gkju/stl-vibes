#pragma once

#include "detail/bare.hpp"
#include "fastset.hpp"

namespace vibes {
namespace detail::bminus {

// The changes that wait. They pass through like things on a conveyor belt: a new one
// goes in, and the one that came in room calls earlier is made.
template<class Layout, class Mapped, class Hint, int Room>
struct waiting {
    using Key = typename Layout::key_type;
    static constexpr int room = Room, halfway = room / 2;
    static_assert(room == 16 || room == 32);

    alignas(64) Key key[room] = {};
    cells<std::conditional_t<std::is_same_v<Mapped, none>, absent<2>, Mapped>, room> mapped;
    Hint hint[room];
    std::uint32_t live = 0, erases = 0; // One bit for each place.
    int next = 0;                       // The place for the next one, which is also the oldest.

    waiting() = default;
    waiting(waiting&& o) noexcept { take(o); }
    waiting& operator=(waiting&& o) noexcept {
        if (this != &o) {
            clear();
            take(o);
        }
        return *this;
    }
    ~waiting() { clear(); }

    bool holds_value(int i) const noexcept { return (live & ~erases) >> i & 1; }
    void drop(int i) noexcept {
        if (holds_value(i)) mapped.destroy(i);
        live &= ~(1u << i);
    }
    void clear() noexcept {
        if constexpr (!std::is_trivially_destructible_v<Mapped>) for (int i = 0; i < room; ++i) drop(i);
        live = next = 0;
    }
    // Search from the root for those that wait. For when nodes went back to the allocator.
    void forget_places() noexcept { for (Hint& h : hint) h = {}; }
    // The last change to k that waits, or -1.
    int find(Key k) const noexcept {
        const std::uint64_t found = Layout::template matches<room>(key, k) & live;
        if (!found) [[likely]] return -1;
        // Turn the ring so that the oldest is bit 0.
        const std::uint64_t in_order = (found >> next | found << (room - next)) & ((std::uint64_t{1} << room) - 1);
        return (std::bit_width(in_order) - 1 + next) % room;
    }

private:
    void take(waiting& o) noexcept { // Hints are left behind, as the tree may be another one.
        std::copy(o.key, o.key + room, key);
        for (int i = 0; i < room; ++i) {
            hint[i] = {};
            if (o.holds_value(i)) mapped.take_one(i, o.mapped, i);
        }
        live = std::exchange(o.live, 0);
        erases = o.erases;
        next = std::exchange(o.next, 0);
    }
};

// Base is a bare_set or bare_map with the leaves of lazyset.
template<class Base, class Key, class Mapped>
class buffered : private Base {
    using tree = typename Base::tree;
    using layout = typename Base::layout;
    using leaf = typename Base::leaf;
    using cursor = typename tree::cursor;
    static constexpr bool is_map = !std::is_same_v<Mapped, none>;
    static constexpr bool waits = tree::lazy; // Otherwise there is nothing to gain, and every change is made at once.
    static constexpr int room = 16, halfway = room / 2;
    struct nothing {};
    template<class T> using kept = typename Base::template kept<T>; // Making the changes that wait can move what an argument refers to.

    template<class> friend struct inspect; // Defined by the tests.

public:
    using core_type = buffered; // For the tests.
    using typename Base::key_type;
    using typename Base::key_compare;
    using typename Base::allocator_type;
    using typename Base::size_type;
    using typename Base::value_type;

    buffered() = default;
    explicit buffered(const key_compare& comp, const allocator_type& alloc = allocator_type()) : Base(comp, alloc) {}
    explicit buffered(const allocator_type& alloc) : Base(alloc) {}
    template<input_iterator I>
    buffered(I first, I last, const key_compare& comp = key_compare(), const allocator_type& alloc = allocator_type()) : Base(comp, alloc) { insert(first, last); }
    buffered(std::initializer_list<value_type> values, const key_compare& comp = key_compare(), const allocator_type& alloc = allocator_type())
        : buffered(values.begin(), values.end(), comp, alloc) {}
    // Keeps the comparator. Without it, a new container with a default one would be assigned.
    buffered& operator=(std::initializer_list<value_type> values) {
        clear();
        insert(values.begin(), values.end());
        return *this;
    }
    buffered(const buffered& o) : Base(o.settled()) {}
    buffered(buffered&&) = default;
    buffered& operator=(const buffered& o) {
        if (this == std::addressof(o)) return *this;
        const Base& from = o.settled();
        forget();
        Base::operator=(from);
        return *this;
    }
    buffered& operator=(buffered&& o) noexcept(std::is_nothrow_move_assignable_v<Base>) {
        if (this == std::addressof(o)) return *this;
        forget();
        Base::operator=(static_cast<Base&&>(o));
        wait_ = std::move(o.wait_);
        return *this;
    }

    // Add k, or remove it, some time before anything can tell the difference. Up to 16
    // such changes wait, and each call makes the oldest of them. If that runs out of
    // memory, the call throws, the old change goes on waiting, and the new one is lost.
    void only_insert(const Key& k) requires(!is_map) { wait_for(k, false); }
    template<class... Args> requires is_map
    void only_insert(const Key& k, Args&&... args) { wait_for(k, false, std::forward<Args>(args)...); }
    void only_erase(const Key& k) { wait_for(k, true); }
    template<input_iterator I>
    void insert(I first, I last) {
        for (; first != last; ++first) {
            if constexpr (is_map) {
                auto&& v = *first;
                only_insert(v.first, v.second);
            } else only_insert(*first);
        }
    }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }
    // Make all changes that wait.
    void settle() const { settled(); }

    // Doesn't disturb what waits.
    bool contains(const Key& k) const {
        if constexpr (waits) if (const int i = wait_.find(k); i >= 0) return !(wait_.erases >> i & 1);
        return Base::contains(k);
    }
    template<class Q> requires transparent<key_compare>
    bool contains(const Q& q) const {
        const kept<Q> copy = q;
        return settled().contains(copy);
    }

    // These make the changes that wait only if one of them is to k.
    bool insert(kept<Key> k) requires(!is_map) { return ready(k).insert(k); }
    template<class... Args> requires is_map
    bool try_emplace(kept<Key> k, Args&&... args) {
        if constexpr (waits) if (wait_.find(k) >= 0) [[unlikely]] {
            if (contains(k)) return false; // This leaves the arguments alone.
            Mapped m(std::forward<Args>(args)...);
            return settled().try_emplace(k, std::move(m));
        }
        return Base::try_emplace(k, std::forward<Args>(args)...);
    }
    template<class M> requires is_map
    bool insert_or_assign(kept<Key> k, M&& m) {
        if constexpr (waits) if (wait_.find(k) >= 0) [[unlikely]] {
            Mapped copy(std::forward<M>(m));
            return settled().insert_or_assign(k, std::move(copy));
        }
        return Base::insert_or_assign(k, std::forward<M>(m));
    }
    decltype(auto) operator[](kept<Key> k) requires is_map { return ready(k)[k]; }
    decltype(auto) at(kept<Key> k) requires is_map { return ready(k).at(k); }
    decltype(auto) at(kept<Key> k) const requires is_map { return ready(k).at(k); }
    bool erase(kept<Key> k) {
        const bool erased = ready(k).erase(k);
        check_places();
        return erased;
    }
    auto find(kept<Key> k) { return ready(k).find(k); }
    auto find(kept<Key> k) const { return ready(k).find(k); }

    // Everything else makes them first.
    size_type size() const { return settled().size(); }
    [[nodiscard]] bool empty() const { return settled().empty(); }
    auto lower_bound(kept<Key> k) { return settled().lower_bound(k); }
    auto lower_bound(kept<Key> k) const { return settled().lower_bound(k); }
    auto upper_bound(kept<Key> k) { return settled().upper_bound(k); }
    auto upper_bound(kept<Key> k) const { return settled().upper_bound(k); }
    auto first() { return settled().first(); }
    auto first() const { return settled().first(); }
    auto last() { return settled().last(); }
    auto last() const { return settled().last(); }
    template<class F>
    void for_each(F f) { settled().for_each(std::move(f)); }
    template<class F>
    void for_each(F f) const { settled().for_each(std::move(f)); }
    template<class F>
    void for_each(kept<Key> lo, kept<Key> hi, F f) { settled().for_each(lo, hi, std::move(f)); }
    template<class F>
    void for_each(kept<Key> lo, kept<Key> hi, F f) const { settled().for_each(lo, hi, std::move(f)); }
    // After this, any number of threads may read at the same time until the next change.
    void sort_leaves() const {
        const Base& b = settled();
        if constexpr (waits) b.sort_leaves();
    }

    using Base::get_allocator;
    using Base::key_comp;
    void clear() noexcept {
        forget();
        Base::clear();
    }
    void swap(buffered& o) noexcept(noexcept(std::declval<Base&>().swap(o))) {
        Base::swap(o);
        std::swap(wait_, o.wait_);
    }
    friend void swap(buffered& a, buffered& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
    friend bool operator==(const buffered& a, const buffered& b) { return a.settled() == b.settled(); }
    template<class P>
    friend size_type erase_if(buffered& s, P pred) { return erase_if(s.settled(), std::move(pred)); }

private:
    Base& settled() {
        if constexpr (waits) if (wait_.live) finish_all();
        return *this;
    }
    // Reads settle as well, like they sort leaves.
    const Base& settled() const { return const_cast<buffered*>(this)->settled(); }
    Base& ready(const Key& k) {
        if constexpr (waits) if (wait_.find(k) >= 0) [[unlikely]] finish_all();
        return *this;
    }
    const Base& ready(const Key& k) const { return const_cast<buffered*>(this)->ready(k); }
    void forget() noexcept { if constexpr (waits) wait_.clear(); }

    template<class... Args>
    void wait_for(const Key& k, bool erases, Args&&... args) {
        if constexpr (!waits) {
            if (erases) Base::erase(k);
            else if constexpr (is_map) Base::try_emplace(k, std::forward<Args>(args)...);
            else Base::insert(k);
        } else {
            const Key key = k; // k may lie inside the tree.
            const int i = wait_.next;
            if (erases) finish(i);
            else {
                Mapped m(std::forward<Args>(args)...);
                finish(i);
                wait_.mapped.make(i, std::move(m));
            }
            wait_.key[i] = key;
            wait_.live |= 1u << i;
            wait_.erases = (wait_.erases & ~(1u << i)) | std::uint32_t{erases} << i;
            wait_.hint[i] = this->tree_.approach(key, this->comp_);
            advance((wait_.next + halfway) % room);
            wait_.next = (wait_.next + 1) % room;
        }
    }
    void advance(int i) noexcept { if (wait_.live >> i & 1) this->tree_.advance(wait_.hint[i], wait_.key[i], this->comp_); }
    // Make the change in one place, which is then empty. Only this can run out of memory,
    // and then nothing has happened.
    void finish(int i) {
        if (!(wait_.live >> i & 1)) return;
        const Key k = wait_.key[i];
        const index l = wait_.hint[i].node;
        const bool erases = wait_.erases >> i & 1;
        int p = -1;
        if (this->tree_.settles(wait_.hint[i], k, p)) [[likely]] {
            if ((p >= 0) != erases) return wait_.drop(i); // There already, or not there.
            if (erases && this->tree_.can_erase_here(l)) [[likely]] {
                layout::destroy(this->tree_.at(l), p);
                this->tree_.erase_here(l, p);
                return wait_.drop(i);
            }
            if (!erases && !this->tree_.full(l)) [[likely]] {
                this->tree_.insert_here(l, [&](leaf& to, int at) { put(to, at, k, i); });
                return wait_.drop(i);
            }
        }
        if (erases) {
            this->remove(k);
            check_places();
        } else if (cursor c; !place_of(c, k)) {
            // The value stays here until nothing can fail any more.
            if (this->tree_.small() && !this->tree_.prepare_few(this->alloc_)) insert_few(c.pos, k, i);
            else {
                this->tree_.prepare(this->alloc_, c, k, this->comp_);
                this->tree_.insert(c, [&](leaf& to, int at, index) { put(to, at, k, i); });
            }
        }
        wait_.drop(i);
    }
    // Whether k is there. If not, c is where it belongs.
    bool place_of(cursor& c, const Key& k) const {
        if (!this->tree_.small()) return this->tree_.locate(c, k, this->comp_);
        c.leaf = 0;
        return this->tree_.find_few(c.pos, k, this->comp_);
    }
    void insert_few(int at, Key k, int i) noexcept {
        if constexpr (is_map) this->tree_.insert_few(at, std::move(k), std::move(wait_.mapped[i]));
        else this->tree_.insert_few(at, std::move(k), none{});
    }
    // A container that became empty has given its nodes back. The places that waiting
    // changes remember are then gone, even if there is a new tree later.
    void check_places() noexcept {
        if constexpr (waits) if (this->tree_.small()) [[unlikely]] wait_.forget_places();
    }
    void put(leaf& to, int at, Key k, int i) noexcept {
        if constexpr (is_map) layout::put(to, at, std::move(k), std::move(wait_.mapped[i]));
        else layout::put(to, at, std::move(k), none{});
    }
    [[gnu::noinline]] void finish_all() {
        for (int j = halfway; j < room; ++j) advance((wait_.next + j) % room);
        for (int j = 0; j < room; ++j) finish((wait_.next + j) % room);
        wait_.next = 0;
    }

    [[no_unique_address]] std::conditional_t<waits, waiting<layout, Mapped, typename tree::hint, room>, nothing> wait_;
};

} // namespace detail::bminus

// lazyset with a small buffer and without iterators, for sets too large for the cache
// that many keys go into or out of. only_insert and only_erase don't say if they changed
// anything. That lets the memory find the place for 16 of them at the same time.
//
// The rules of lazyset hold, and one more: any function but contains can make the
// changes that wait, so it writes, also when the set is const. After sort_leaves() none
// wait. size() is exact, and so has to make them first.
template<class Key, class Compare = std::less<Key>, class Allocator = std::allocator<Key>>
using fastbufferset = detail::bminus::buffered<detail::bminus::bare_set<Key, Compare, Allocator, detail::bminus::write_layout<Key, detail::bminus::none, Compare>>, Key, detail::bminus::none>;

// The same for maps. only_insert leaves an old value alone, like try_emplace.
template<class Key, class T, class Compare = std::less<Key>, class Allocator = std::allocator<std::pair<const Key, T>>>
using fastbuffermap = detail::bminus::buffered<detail::bminus::bare_map<Key, T, Compare, Allocator, detail::bminus::write_layout<Key, T, Compare>>, Key, T>;

} // namespace vibes
