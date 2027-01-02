#pragma once

#include "detail/checked.hpp"
#include "detail/failure.hpp"
#include "detail/found.hpp"
#include "detail/segments.hpp"
#include "detail/values.hpp"

#include <atomic>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>

#if defined(__SANITIZE_ADDRESS__)
#define VIBES_WATCHED_ADDRESSES 1
#elif defined(__has_feature)
#define VIBES_WATCHED_ADDRESSES __has_feature(address_sanitizer)
#else
#define VIBES_WATCHED_ADDRESSES 0
#endif

namespace vibes {
namespace detail::hashing {

template<class Key, class Mapped>
struct flat_cell {
    Key key;
    Mapped value;
    template<class K, class... Args>
    explicit flat_cell(K&& k, Args&&... args) : key(std::forward<K>(k)), value(std::forward<Args>(args)...) {}
};
template<class Key>
struct flat_cell<Key, void> {
    Key key;
    template<class K>
    explicit flat_cell(K&& k) : key(std::forward<K>(k)) {}
};

template<class Key, class Mapped>
struct flat_types {
    using value_type = std::pair<const Key, Mapped>;
    using mapped_type = Mapped;
    static constexpr bool is_map = true;
};
template<class Key>
struct flat_types<Key, void> {
    using value_type = Key;
    static constexpr bool is_map = false;
};

// Counts erasures in the low half, and in the high half whatever gives positions
// a new meaning. It only grows, so an iterator can tell that nothing has changed.
struct change_count {
    static constexpr std::uint64_t one_move = std::uint64_t{1} << 32;
    std::uint64_t n = 0;

    void erased() noexcept { ++n; }
    void moved() noexcept { n += one_move; }
    static void swapped(change_count& a, change_count& b) noexcept { a.n = b.n = std::max(a.n, b.n) + one_move; }
};

// Where begin() last found the first element. Otherwise a loop that erases the first element until none is left
// would search the empty start again each time. Insertions don't have to know about it: an erasure makes the
// size smaller by one and the change_count larger by one, so their sum only stays the same if nothing was
// inserted or moved. Several threads may call begin() at once, and then all of them find the same.
class first_seen {
    static constexpr std::uint64_t never = ~std::uint64_t{0};
    mutable std::atomic<std::size_t> at_{0};
    mutable std::atomic<std::uint64_t> then_{never};

public:
    first_seen() = default;
    // Belongs to one container. A copy starts without it.
    first_seen(const first_seen&) noexcept {}
    first_seen& operator=(const first_seen&) noexcept { return *this; }

    std::uint64_t then() const noexcept { return then_.load(std::memory_order_acquire); }
    std::size_t at() const noexcept { return at_.load(std::memory_order_relaxed); }
    void found(std::size_t at, std::uint64_t now) const noexcept {
        at_.store(at, std::memory_order_relaxed);
        then_.store(now, std::memory_order_release);
    }
};

// Elements of up to this many bytes may sit in the table itself.
#ifndef VIBES_MOST_BYTES_IN_TABLE
#define VIBES_MOST_BYTES_IN_TABLE 256
#endif

// Whether elements sit in the table. They must be small, and moving them must not
// throw, so that growth can't fail half-way. The others stay in an element_store
// and never move.
template<class Key, class Mapped, class Allocator>
constexpr bool sits_in_table() {
    if constexpr (std::is_void_v<Mapped>) return sits_in_table<Key, char, Allocator>();
    // A type that contains such a map of itself is incomplete here.
    else if constexpr (!requires { sizeof(Mapped); }) return false;
    // Some allocators want to see every construction and destruction.
    else if constexpr (requires(Allocator& a, char* c) { a.construct(c); } || requires(Allocator& a, char* c) { a.destroy(c); }) return false;
    else return std::is_nothrow_move_constructible_v<Key> && std::is_nothrow_move_constructible_v<Mapped> && sizeof(Key) <= VIBES_MOST_BYTES_IN_TABLE && sizeof(Mapped) <= VIBES_MOST_BYTES_IN_TABLE &&
        sizeof(flat_cell<Key, Mapped>) <= VIBES_MOST_BYTES_IN_TABLE + 8 && alignof(flat_cell<Key, Mapped>) <= 64;
}

// Everything the fast and fastfast containers share.
template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class flat_table : public flat_types<Key, Mapped> {
protected:
    using types = flat_types<Key, Mapped>;
    using types::is_map;
    static constexpr bool keeps_keys = plain_key<Key, Hash, Equal>;
    static constexpr bool inside = sits_in_table<Key, Mapped, Allocator>();
    using element = flat_cell<Key, Mapped>;
    using line = std::conditional_t<keeps_keys, line_of_keys<Key, std::conditional_t<inside, Mapped, std::uint32_t>>,
                                    std::conditional_t<inside, line_of_tags<element>, line_of_numbers>>;
    using index = segments<line>;
    using spot = typename index::spot;
    struct no_store {};
    using store = std::conditional_t<inside, no_store, element_store<element>>;
    // Right where an element is. Good until something is erased or moves.
    static auto which_spot() { if constexpr (inside) return spot(); else return typename store::spot(); }
    using seen_spot = decltype(which_spot());
    using alloc_traits = std::allocator_traits<Allocator>;
    // A stand-in for void, so that signatures below stay valid for sets.
    using mapped = std::conditional_t<is_map, Mapped, char>;
    template<class Q>
    static constexpr bool other_key = !keeps_keys && transparent<Hash> && transparent<Equal>;

    friend struct inspect;

public:
    using key_type = Key;
    using value_type = typename types::value_type;
    using hasher = Hash;
    using key_equal = Equal;
    using allocator_type = Allocator;
    using size_type = std::size_t;

    flat_table() = default;
    explicit flat_table(size_type n, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : hash_(hash), equal_(equal), alloc_(alloc) { reserve(n); }
    flat_table(size_type n, const Allocator& alloc) : flat_table(n, Hash(), Equal(), alloc) {}
    flat_table(size_type n, const Hash& hash, const Allocator& alloc) : flat_table(n, hash, Equal(), alloc) {}
    explicit flat_table(const Allocator& alloc) : alloc_(alloc) {}

    flat_table(const flat_table& o)
        : flat_table(0, o.hash_, o.equal_, alloc_traits::select_on_container_copy_construction(o.alloc_)) { copy_elements(o); }
    flat_table(flat_table&& o) noexcept(std::is_nothrow_copy_constructible_v<Hash> && std::is_nothrow_copy_constructible_v<Equal>)
        : hash_(o.hash_), equal_(o.equal_), alloc_(std::move(o.alloc_)) { steal(o); }
    flat_table(const flat_table& o, const std::type_identity_t<Allocator>& alloc) : flat_table(0, o.hash_, o.equal_, alloc) { copy_elements(o); }
    flat_table(flat_table&& o, const std::type_identity_t<Allocator>& alloc) : flat_table(0, o.hash_, o.equal_, alloc) { take(o); }
    ~flat_table() { destroy(); }

    flat_table& operator=(const flat_table& o) {
        if (this == std::addressof(o)) return *this;
        constexpr bool propagate = alloc_traits::propagate_on_container_copy_assignment::value;
        // If a functor assignment throws the old keys might no longer be reachable.
        constexpr bool can_reuse = inside && !always_move && std::is_nothrow_copy_assignable_v<Hash>
            && std::is_nothrow_copy_assignable_v<Equal> && (!propagate || std::is_nothrow_copy_assignable_v<Allocator>);
        using reuse = typename index::reuse;
        const auto how = can_reuse && (!propagate || alloc_ == o.alloc_) ? index_.space_for(o.index_) : reuse::none;
        if (how == reuse::none) destroy();
        if constexpr (propagate) alloc_ = o.alloc_;
        hash_ = o.hash_;
        equal_ = o.equal_;
        if (how != reuse::none) {
            changes_.moved();
            index_.copy_over(o.index_, how);
        } else copy_elements(o);
        return *this;
    }
    flat_table& operator=(flat_table&& o) noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_move_assignable_v<Hash> &&
                                                   std::is_nothrow_move_assignable_v<Equal>) {
        if (this == std::addressof(o)) return *this;
        destroy();
        hash_ = std::move(o.hash_);
        equal_ = std::move(o.equal_);
        if constexpr (alloc_traits::propagate_on_container_move_assignment::value) alloc_ = std::move(o.alloc_);
        take(o);
        return *this;
    }

    allocator_type get_allocator() const noexcept { return alloc_; }
    hasher hash_function() const { return hash_; }
    key_equal key_eq() const { return equal_; }

    [[nodiscard]] bool empty() const noexcept { return index_.size() == 0; }
    size_type size() const noexcept { return index_.size(); }
    size_type max_size() const noexcept {
        const auto most = std::min<size_type>(static_cast<size_type>(std::numeric_limits<std::ptrdiff_t>::max()) / (2 * sizeof(element)), index::most_cells);
        return inside ? most : std::min<size_type>(most, std::numeric_limits<std::uint32_t>::max() / 2);
    }
    // About how many elements fit before the table grows.
    size_type capacity() const noexcept { return index_.limit(); }

    void clear() noexcept {
        destroy_elements();
        index_.forget_all();
        if constexpr (!inside) store_.forget_all();
        changes_.moved();
    }

    void reserve(size_type n) { if (n > index_.limit()) rebuild(n); }
    void shrink_to_fit() {
        if (empty()) destroy();
        else rebuild(size());
    }

    // There are no buckets with elements of their own, so this is only for code
    // that looks at how full a table is, or wants to set its size.
    size_type bucket_count() const noexcept { return std::max<size_type>(1, capacity()); }
    size_type max_bucket_count() const noexcept { return max_size(); }
    float load_factor() const noexcept { return static_cast<float>(size()) / static_cast<float>(bucket_count()); }
    float max_load_factor() const noexcept { return 1.0f; }
    void max_load_factor(float) noexcept {} // The standard allows ignoring it.
    void rehash(size_type n) {
        if (n) reserve(n);
        else shrink_to_fit();
    }

    void swap(flat_table& o) noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_swappable_v<Hash> && std::is_nothrow_swappable_v<Equal>) {
        using std::swap;
        if constexpr (alloc_traits::propagate_on_container_swap::value) swap(alloc_, o.alloc_);
        swap(hash_, o.hash_);
        swap(equal_, o.equal_);
        swap(index_, o.index_);
        if constexpr (!inside) swap(store_, o.store_);
        change_count::swapped(changes_, o.changes_);
    }

    // ------------------------------------------------------- lookup

    bool contains(const Key& k) const {
        if constexpr (keeps_keys) return index_.has(hash_with(hash_, k), k);
        else return static_cast<bool>(search(k));
    }
    size_type count(const Key& k) const { return contains(k); }
    template<class Q> requires other_key<Q> bool contains(const Q& q) const { return static_cast<bool>(search(q)); }
    template<class Q> requires other_key<Q> size_type count(const Q& q) const { return contains(q); }

    // The stored key of a set or the value of a map, or nothing. It works like a
    // pointer that can't be moved to a neighbour, and is good until the next
    // insertion, erasure or reserve().
    found<const Key> get(const Key& k) const requires (!is_map) { return key_or_nothing(search(k)); }
    found<mapped> get(const Key& k) requires is_map { return value_or_nothing(search(k)); }
    found<const mapped> get(const Key& k) const requires is_map { return value_or_nothing(search(k)); }
    template<class Q> requires (other_key<Q> && !is_map) found<const Key> get(const Q& q) const { return key_or_nothing(search(q)); }
    template<class Q> requires (other_key<Q> && is_map) found<mapped> get(const Q& q) { return value_or_nothing(search(q)); }
    template<class Q> requires (other_key<Q> && is_map) found<const mapped> get(const Q& q) const { return value_or_nothing(search(q)); }

    // These references are as short-lived as what get() returns.
    mapped& at(const Key& k) requires is_map { return value_at(existing(search(k))); }
    const mapped& at(const Key& k) const requires is_map { return value_at(existing(search(k))); }
    mapped& operator[](const Key& k) requires is_map { return value_at(put(k).first); }
    mapped& operator[](Key&& k) requires is_map { return value_at(put(std::move(k)).first); }

    // f(key) for a set, f(key, value) for a map. If f returns a bool, false
    // stops the loop. f must not insert or erase.
    template<class F>
    void for_each(F f) const { each([&](auto&& at) { return call(f, *this, at); }); }
    template<class F>
    void for_each(F f) requires is_map { each([&](auto&& at) { return call(f, *this, at); }); }

    // ------------------------------------------------------ removal

    size_type erase(const Key& k) { return erase_found(k); }
    template<class Q> requires other_key<Q> size_type erase(const Q& q) { return erase_found(q); }

    // Erases what pred(key) or pred(key, value) accepts.
    template<class Pred>
    friend size_type erase_if(flat_table& t, Pred pred) {
        const size_type before = t.size();
        t.index_.for_each([&](spot at) { if (call(pred, t, at)) t.erase_at(at, t.hash_of()(at)); });
        return before - t.size();
    }

    friend bool operator==(const flat_table& a, const flat_table& b) {
        if (a.size() != b.size()) return false;
        bool same = true;
        a.each([&](auto&& at) {
            const spot other = b.search(a.key_at(at));
            if (!other) same = false;
            else if constexpr (is_map) same = a.value_at(at) == b.value_at(other);
            else same = a.key_at(at) == b.key_at(other);
            return same;
        });
        return same;
    }

protected:
    const Key& key_at(spot at) const noexcept {
        if constexpr (keeps_keys) return line::keys(at.g)[at.i];
        else if constexpr (inside) return index::cell_at(at)->key;
        else return store_[*index::cell_at(at)].key;
    }
    mapped& value_at(spot at) const noexcept requires is_map {
        if constexpr (!inside) return store_[*index::cell_at(at)].value;
        else if constexpr (keeps_keys) return *index::cell_at(at);
        else return index::cell_at(at)->value;
    }
    static const Key& key_at(const element& e) noexcept { return e.key; }
    static mapped& value_at(element& e) noexcept requires is_map { return e.value; }
    static const Key& key_at(const seen_spot& at) noexcept requires (!inside) { return at.e->key; }
    static mapped& value_at(const seen_spot& at) noexcept requires (!inside && is_map) { return at.e->value; }

    // f(spot) or f(element) for every element, in the order of the memory.
    template<class F>
    void each(F f) const {
        if constexpr (inside) index_.for_each(f);
        else store_.for_each(f);
    }

    // Comparing a few strings, or the lengths of long ones, takes less time than hashing one.
    static constexpr bool texts = !keeps_keys && keys_suffice<Key, Hash, Equal> && standard_text_hash<Hash>;
    template<class Q>
    bool by_key([[maybe_unused]] const Q& q, [[maybe_unused]] bool few) const noexcept {
        if constexpr (texts) return (few || (q.size() > 128 && size() <= 20)) && index_.lone();
        else return false;
    }
    template<class Q>
    spot search_by_key(const Q& q) const {
        const auto same = [&](spot at) { return static_cast<bool>(equal_(q, key_at(at))); };
        if (size() == 1) {
            const spot at = index_.single();
            return branch_on(same(at)) ? at : spot();
        }
        // Long strings of equal length often start the same, as the paths of files do, but seldom also end the same.
        if constexpr (texts) if (q.size() > 128) {
            const auto same_end = [&](spot at) {
                const Key& k = key_at(at);
                constexpr std::size_t end = 8 / sizeof(*q.data());
                return k.size() == q.size() && !std::memcmp(k.data() + q.size() - end, q.data() + q.size() - end, 8) && same(at);
            };
            return index_.find_in_only(same_end);
        }
        return index_.find_in_only(same);
    }
    struct place_and_hash {
        spot at;
        std::uint64_t hash; // 0 if there is only one group, and nobody needs it.
    };
    template<class Q>
    place_and_hash look(const Q& q) const {
        if (by_key(q, size() <= VIBES_MOST_WITHOUT_HASH)) return {search_by_key(q), 0};
        const std::uint64_t h = hash_with(hash_, q);
        return {search(q, h), h};
    }
    template<class Q>
    spot search(const Q& q) const { return look(q).at; }
    template<class Q>
    spot search(const Q& q, std::uint64_t h) const {
        return index_.find(h, q, [&](spot at) {
            if constexpr (keeps_keys) return true;
            else return equal_(key_at(at), q);
        });
    }

    struct placed {
        spot first;
        bool second; // Whether it is new.
        std::uint64_t hash;
    };
    // Finds the key, or adds it with a value made from args.
    template<class K, class... Args>
    placed put(K&& k, Args&&... args) {
        const bool compare = by_key(k, size() < 2);
        if (compare) if (const spot at = search_by_key(k)) return {at, false, 0};
        const std::uint64_t h = hash_with(hash_, k); // An element that is added needs it anyway.
        if (!compare) if (const spot at = search(k, h)) return {at, false, h};
        if constexpr (!inside) {
            // The arguments may refer to elements, so make the new one first. It is in nobody's way.
            struct pending {
                flat_table& t;
                typename store::ticket ticket;
                bool made = false, kept = false;
                ~pending() {
                    if (kept) return;
                    if (made) alloc_traits::destroy(t.alloc_, std::addressof(t.store_[ticket.n]));
                    t.store_.cancel(ticket);
                }
            } p{*this, store_.prepare(alloc_)};
            element& e = store_[p.ticket.n];
            alloc_traits::construct(alloc_, std::addressof(e), std::forward<K>(k), std::forward<Args>(args)...);
            p.made = true;
            index_.make_room(alloc_, h, hash_of());
            const spot at = index_.add_at(h);
            line::set(at.g, at.i, h, e.key);
            *index::cell_at(at) = p.ticket.n;
            store_.commit(p.ticket);
            p.kept = true;
            return {at, true, h};
        } else {
            if (!index_.has_room(h) || pace_.due(size() / 8)) [[unlikely]] return {fill_grown(h, std::forward<K>(k), std::forward<Args>(args)...), true, h};
            return {fill(h, std::forward<K>(k), std::forward<Args>(args)...), true, h};
        }
    }

    void erase_at(spot at, std::uint64_t h) noexcept {
        if constexpr (!inside) {
            const std::uint32_t n = *index::cell_at(at);
            alloc_traits::destroy(alloc_, std::addressof(store_[n]));
            store_.give_back(n);
        } else if constexpr (index::cell_bytes != 0) std::destroy_at(index::cell_at(at));
        index_.remove(at, h);
        changes_.erased();
    }

    // ------------------------------------------- positions, for iterators

    // Where an iterator is: the number of the element, or of the cell if the elements are inside, and the element.
    struct landed {
        std::size_t pos = npos;
        seen_spot at{};
    };
    landed land_at(std::size_t pos) const noexcept { return pos == npos ? landed() : landed{pos, seen_at(pos)}; }
    [[gnu::always_inline]] landed first() const noexcept {
        if constexpr (inside) {
            if (const spot at = index_.first_in_first_group()) [[likely]] return {at.i, at};
            if (empty()) return {};
        }
        return first_further_on();
    }
    [[gnu::noinline]] landed first_further_on() const noexcept { return land_at(first_number()); }
    std::size_t first_number() const noexcept {
        const std::uint64_t now = index_.size() + changes_.n;
        const std::size_t from = first_.then() == now ? first_.at() : 0;
        std::size_t n;
        if constexpr (inside) n = index_.first(from);
        else n = store_.first(from);
        if (n != from || !from) first_.found(n, now);
        return n;
    }
    std::size_t next(std::size_t pos) const noexcept { if constexpr (inside) return index_.next(pos); else return store_.next(pos); }
    // Whether step() finds every element that follows, so that there is no need to ask next().
    bool steps_reach_all() const noexcept { if constexpr (inside) return index_.lone_segment(); else return false; }
    bool holds(std::size_t pos) const noexcept { if constexpr (inside) return index_.holds(pos); else return store_.holds(pos); }
    std::size_t usual(std::size_t pos) const noexcept { if constexpr (inside) return index_.usual(pos); else return pos; }
    seen_spot seen_at(std::size_t pos) const noexcept { if constexpr (inside) return index_.at(pos); else return store_.at(pos); }
    // Goes on to the next element if that is close by.
    bool step(seen_spot& at, std::size_t& pos) const noexcept { if constexpr (inside) return index_.step(at, pos); else return store_.step(at, pos); }
    std::size_t position(spot at, std::uint64_t h) const noexcept {
        if constexpr (inside) return index_.number(at, h);
        else return *index::cell_at(at);
    }
    template<class Q>
    std::size_t position_of(const Q& q) const {
        const auto [at, h] = look(q);
        return at ? position(at, h) : npos;
    }

    // For a text that is in no std::string.
    std::size_t position_of_text(std::string_view q) const requires (texts && std::is_same_v<Key, std::string>) {
        const auto same = [&](spot at) { return key_at(at) == q; };
        if (by_key(q, size() <= VIBES_MOST_WITHOUT_HASH)) {
            const spot at = index_.find_in_only(same);
            return at ? position(at, 0) : npos;
        }
#if VIBES_WIDE_PRODUCT
        const std::uint64_t h = hash_bytes(q.data(), q.size());
#else
        const std::uint64_t h = mix(static_cast<std::uint64_t>(std::hash<std::string_view>()(q)));
#endif
        const spot at = index_.find(h, q, same);
        return at ? position(at, h) : npos;
    }

    template<class V>
    placed put_value(V&& v) {
        if constexpr (is_map) return put(std::forward<V>(v).first, std::forward<V>(v).second);
        else return put(std::forward<V>(v));
    }
    template<class... Args>
    placed put_made(Args&&... args) {
        if constexpr (is_map) {
            if constexpr (first_of_two<Key, Args...>) return put(std::forward<Args>(args)...);
            else if constexpr (just_one<value_type, Args...> || just_one<std::pair<Key, Mapped>, Args...>) return put_value(std::forward<Args>(args)...);
            else return put_value(std::pair<Key, Mapped>(std::forward<Args>(args)...));
        } else {
            if constexpr (just_one<Key, Args...>) return put(std::forward<Args>(args)...);
            else return put(Key(std::forward<Args>(args)...));
        }
    }
    template<class K, class M>
    placed put_or_assign(K&& k, M&& m) requires is_map {
        const auto at = put(std::forward<K>(k), std::forward<M>(m));
        if (!at.second) value_at(at.first) = std::forward<M>(m);
        return at;
    }

private:
    found<const Key> key_or_nothing(spot at) const noexcept { return at ? found<const Key>(key_at(at)) : nullptr; }
    found<mapped> value_or_nothing(spot at) const noexcept requires is_map { return at ? found<mapped>(value_at(at)) : nullptr; }
    static spot existing(spot at) {
        if (!at) ::vibes::detail::fail<std::out_of_range>("vibes: no such key");
        return at;
    }
    template<class F, class Self, class At>
    static decltype(auto) call(F& f, Self& self, At&& at) {
        if constexpr (!is_map) return f(self.key_at(at));
        else if constexpr (std::is_const_v<Self>) return f(self.key_at(at), std::as_const(self.value_at(at)));
        else return f(self.key_at(at), self.value_at(at));
    }

    // Hashes the element of a cell again, when the table grows. An line_of_numbers has kept what is needed.
    auto hash_of() const noexcept {
        if constexpr (!inside && !keeps_keys) return [](spot at) noexcept -> std::uint64_t { return line::hashes(at.g)[at.i]; };
        else return [this](spot at) noexcept(std::is_nothrow_invocable_v<const Hash&, const Key&>) -> std::uint64_t {
            // During growth there are cells in two tables, but a spot points right at its cell.
            return hash_with(hash_, key_at(at));
        };
    }

    // On its own, so that insertions that don't grow the table stay small.
    template<class K, class... Args>
#if defined(__GNUC__)
    [[gnu::noinline, gnu::cold]]
#endif
    spot fill_grown(std::uint64_t h, K&& k, Args&&... args) {
        // The arguments may refer to elements that are about to move.
        element made(std::forward<K>(k), std::forward<Args>(args)...);
        {
            // Making room may take several steps, and elements have moved even if only a later one throws.
            struct tell {
                change_count& changes;
                ~tell() { changes.moved(); }
            } always{changes_};
            if constexpr (always_move) index_.rebuild_for(alloc_, size() + 1, hash_of());
            index_.make_room(alloc_, h, hash_of());
        }
        if constexpr (is_map) return fill(h, std::move(made.key), std::move(made.value));
        else return fill(h, std::move(made.key));
    }

    template<class K, class... Args>
    spot fill(std::uint64_t h, K&& k, Args&&... args) {
        if constexpr (std::is_nothrow_constructible_v<Key, K> && (!is_map || std::is_nothrow_constructible_v<mapped, Args...>)) {
            const spot at = index_.add_at(h);
            line::set(at.g, at.i, h, k);
            if constexpr (!keeps_keys) ::new (static_cast<void*>(index::cell_at(at))) element(std::forward<K>(k), std::forward<Args>(args)...);
            else if constexpr (is_map) ::new (static_cast<void*>(index::cell_at(at))) Mapped(std::forward<Args>(args)...);
            return at;
        } else {
            // Construction may throw, so it comes first.
            const spot at = index_.next_at(h);
            if constexpr (!keeps_keys) {
                element* const e = ::new (static_cast<void*>(index::cell_at(at))) element(std::forward<K>(k), std::forward<Args>(args)...);
                index_.take(at, h);
                line::set(at.g, at.i, h, e->key);
            } else {
                if constexpr (is_map) ::new (static_cast<void*>(index::cell_at(at))) Mapped(std::forward<Args>(args)...);
                index_.take(at, h);
                line::set(at.g, at.i, h, k);
            }
            return at;
        }
    }
    template<class Q>
    size_type erase_found(const Q& q) {
        const auto [at, h] = look(q);
        if (!at) return 0;
        erase_at(at, h);
        return 1;
    }

    void rebuild(size_type n) {
        if (n > max_size()) ::vibes::detail::fail<std::length_error>("vibes: too many elements");
        index_.rebuild_for(alloc_, n, hash_of());
        if constexpr (inside) changes_.moved();
    }
    void take(flat_table& o) {
        if (alloc_ == o.alloc_) steal(o);
        else {
            copy_elements<true>(o);
            o.destroy();
        }
    }
    void steal(flat_table& o) noexcept {
        index_ = std::exchange(o.index_, {});
        if constexpr (!inside) store_ = std::exchange(o.store_, {});
        changes_.moved();
        o.changes_.moved();
    }
    void destroy_elements() noexcept {
        if constexpr (!inside) store_.for_each([&](element& e) { alloc_traits::destroy(alloc_, std::addressof(e)); });
        else if constexpr (!std::is_trivially_destructible_v<element>) index_.for_each([](spot at) { std::destroy_at(index::cell_at(at)); });
    }
    void destroy() noexcept {
        destroy_elements();
        index_.release(alloc_);
        if constexpr (!inside) store_.release(alloc_);
        changes_.moved();
    }
    // Into an empty table. Every element keeps its place, so nothing is hashed.
    template<bool Move = false>
    void copy_elements(const flat_table& o) {
        if (o.empty()) return;
        if constexpr (!inside) {
            VIBES_TRY {
                store_.copy_all(alloc_, o.store_, [&](element* to, element& from) {
                    if constexpr (Move) alloc_traits::construct(alloc_, to, std::move(from));
                    else alloc_traits::construct(alloc_, to, std::as_const(from));
                });
                index_.template copy_all<false>(alloc_, o.index_);
            } VIBES_CATCH(...) {
                destroy();
                VIBES_THROW_AGAIN;
            }
        } else index_.template copy_all<Move>(alloc_, o.index_);
        changes_.moved();
    }

    [[no_unique_address]] Hash hash_;
    [[no_unique_address]] Equal equal_;
    [[no_unique_address]] Allocator alloc_;

protected:
    index index_;
    [[no_unique_address]] store store_;
    change_count changes_;
    [[no_unique_address]] detail::move_pace pace_;
    first_seen first_;
    const Equal& equal() const noexcept { return equal_; }
};

template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class fastfast_table : public flat_table<Key, Mapped, Hash, Equal, Allocator> {
    using base = flat_table<Key, Mapped, Hash, Equal, Allocator>;
    using base::is_map;
    using mapped = typename base::mapped;

public:
    using typename base::value_type;
    using typename base::size_type;
    using base::base;
    fastfast_table() = default;
    fastfast_table(std::initializer_list<value_type> values, size_type n = 0, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : fastfast_table(values.begin(), values.end(), n, hash, equal, alloc) {}
    fastfast_table(std::initializer_list<value_type> values, size_type n, const Allocator& alloc) : fastfast_table(values, n, Hash(), Equal(), alloc) {}
    fastfast_table(std::initializer_list<value_type> values, size_type n, const Hash& hash, const Allocator& alloc) : fastfast_table(values, n, hash, Equal(), alloc) {}
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    fastfast_table(I first, I last, size_type n = 0, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : base(n, hash, equal, alloc) { insert(first, last); }
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    fastfast_table(I first, I last, size_type n, const Allocator& alloc) : fastfast_table(first, last, n, Hash(), Equal(), alloc) {}
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    fastfast_table(I first, I last, size_type n, const Hash& hash, const Allocator& alloc) : fastfast_table(first, last, n, hash, Equal(), alloc) {}
    fastfast_table& operator=(std::initializer_list<value_type> values) {
        this->clear();
        insert(values);
        return *this;
    }

    // Another name for get().
    auto find(const Key& k) { return this->get(k); }
    auto find(const Key& k) const { return this->get(k); }
    template<class Q> requires (base::template other_key<Q>) auto find(const Q& q) { return this->get(q); }
    template<class Q> requires (base::template other_key<Q>) auto find(const Q& q) const { return this->get(q); }

    // All of these return true if they added an element.
    bool insert(const value_type& v) { return this->put_value(v).second; }
    bool insert(value_type&& v) { return this->put_value(std::move(v)).second; }
    template<class P> requires (is_map && std::is_constructible_v<value_type, P&&> && !std::is_same_v<std::remove_cvref_t<P>, value_type>)
    bool insert(P&& p) { return emplace(std::forward<P>(p)); }
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    void insert(I first, I last) { for (; first != last; ++first) this->put_made(*first); }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }
    template<class... Args>
    bool emplace(Args&&... args) { return this->put_made(std::forward<Args>(args)...).second; }
    template<class M> requires is_map
    bool insert_or_assign(const Key& k, M&& m) { return this->put_or_assign(k, std::forward<M>(m)).second; }
    template<class M> requires is_map
    bool insert_or_assign(Key&& k, M&& m) { return this->put_or_assign(std::move(k), std::forward<M>(m)).second; }

    // The value, old or new, and whether it is new. As short-lived as get().
    template<class... Args> requires is_map
    std::pair<found<mapped>, bool> try_emplace(const Key& k, Args&&... args) { return value_and_new(this->put(k, std::forward<Args>(args)...)); }
    template<class... Args> requires is_map
    std::pair<found<mapped>, bool> try_emplace(Key&& k, Args&&... args) { return value_and_new(this->put(std::move(k), std::forward<Args>(args)...)); }

    friend void swap(fastfast_table& a, fastfast_table& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    std::pair<found<mapped>, bool> value_and_new(const typename base::placed& at) const noexcept requires is_map {
        return {found<mapped>(this->value_at(at.first)), at.second};
    }
};

// The key that an iterator keeps.
template<class Key>
class kept_key {
    static constexpr bool plain = std::is_trivially_copyable_v<Key> && std::is_default_constructible_v<Key>;
    std::conditional_t<plain, Key, std::optional<Key>> k_{};

public:
    // To hand it to a function, without the address of the iterator if possible.
    using handed = std::conditional_t<plain && sizeof(Key) <= 16, const Key, const Key&>;
    struct more {}; // The second half of a text.

    kept_key() = default;
    explicit kept_key(const Key& k) : k_(k) {}
    void take(const Key& k) { k_ = k; } // Uses the memory of the key before.
    handed hand() const noexcept { return whole(); }
    more rest() const noexcept { return {}; }
    static const Key& whole(const Key& k, more) noexcept { return k; }
    const Key& whole() const noexcept {
        if constexpr (plain) return k_;
        else return *k_;
    }
    const Key& shown() const noexcept { return whole(); }
};

// A std::string has a pointer into itself, which would keep the whole iterator in memory. This doesn't. So the
// text can stay in registers if it is short, and compilers leave it out where a loop can't need it.
template<>
class kept_key<std::string> {
    std::uint64_t near_[2]{}; // Up to 15 characters. Otherwise the first says how much room there is at far_.
    std::size_t size_ = 0;
    char* far_ = nullptr;
    mutable std::string* shown_ = nullptr; // For those who want to see a std::string.

    // Every string has a buffer of at least 16 bytes, apart from those of libstdc++'s old ABI and of libc++ on
    // 32-bit systems. libc++ tells the address sanitizer which bytes are in use.
#if (defined(__GLIBCXX__) && !_GLIBCXX_USE_CXX11_ABI) || (defined(_LIBCPP_VERSION) && SIZE_MAX < UINT64_MAX) || VIBES_WATCHED_ADDRESSES
    static constexpr bool all_have_room = false;
#else
    static constexpr bool all_have_room = true;
#endif

    // Memory for n characters, with these in it.
    [[gnu::noinline]] static char* grow(char* old, const char* from, std::size_t n, std::size_t room) {
        char* const to = static_cast<char*>(::operator new(room));
        std::memcpy(to, from, n);
        if (old) ::operator delete(old);
        return to;
    }
    [[gnu::always_inline]] void take(const char* from, std::size_t n) {
        if (far_ && n <= near_[0]) std::memcpy(far_, from, n);
        else {
            const std::size_t room = (n | 15) + 1;
            far_ = grow(far_, from, n, room);
            near_[0] = room;
        }
        size_ = n;
    }
    // Leaves nothing behind, so that compilers see in a loop that there is nothing to free at the next step.
    [[gnu::always_inline]] void forget() noexcept {
        if (shown_) [[unlikely]] drop(nullptr, std::exchange(shown_, nullptr));
    }
    [[gnu::noinline]] static void drop(void* far, std::string* shown) noexcept {
        if (far) ::operator delete(far);
        delete shown;
    }

public:
    // In two halves, which fit into registers. Copied in memory as one, they would be written in small pieces and
    // read in large ones, and the CPU would wait for that.
    struct handed { std::uint64_t near[2]; };
    struct more {
        std::size_t size;
        const char* far;
    };
    struct all { // For calls from rare branches of loops, see whole_key.
        handed k;
        more m;
    };
    static std::string_view text(const handed& k, const more& m) noexcept { return {m.far ? m.far : reinterpret_cast<const char*>(k.near), m.size}; }
    static bool same(const handed& a, const more& am, const handed& b, const more& bm) noexcept {
        if (am.size != bm.size) return false;
        if constexpr (std::endian::native == std::endian::little)
            if (!am.far && !bm.far) return same_near(a, b, am.size);
        return text(a, am) == text(b, bm);
    }
    static bool same(const handed& a, const more& am, const std::string& k) noexcept {
        if (am.size != k.size()) return false;
        if constexpr (all_have_room && std::endian::native == std::endian::little)
            if (!am.far) {
                handed b;
                std::memcpy(b.near, k.data(), 16);
                return same_near(a, b, am.size);
            }
        return text(a, am) == k;
    }

    kept_key() = default;
    explicit kept_key(const std::string& k) { take(k); }
    kept_key(const kept_key& o) : size_(o.size_) {
        if (o.far_) [[unlikely]] {
            take(o.far_, o.size_);
            return;
        }
        near_[0] = o.near_[0];
        near_[1] = o.near_[1];
    }
    kept_key(kept_key&& o) noexcept { swap(o); }
    kept_key& operator=(const kept_key& o) {
        if (this == &o) return *this;
        if (o.far_) [[unlikely]] take(o.far_, o.size_); // Uses the memory of the key before.
        else {
            if (far_) ::operator delete(std::exchange(far_, nullptr));
            near_[0] = o.near_[0];
            near_[1] = o.near_[1];
            size_ = o.size_;
        }
        forget();
        return *this;
    }
    kept_key& operator=(kept_key&& o) noexcept {
        swap(o);
        return *this;
    }
    [[gnu::always_inline]] ~kept_key() {
        if (far_ || shown_) [[unlikely]] drop(far_, shown_);
    }
    void swap(kept_key& o) noexcept {
        std::swap(near_[0], o.near_[0]);
        std::swap(near_[1], o.near_[1]);
        std::swap(size_, o.size_);
        std::swap(far_, o.far_);
        std::swap(shown_, o.shown_);
    }

    [[gnu::always_inline]] void take(const std::string& k) { // Inlined, or the iterator would have to be in memory.
        forget();
        const std::size_t n = k.size();
        if (n > 15 || far_) [[unlikely]] return take(k.data(), n);
        if constexpr (all_have_room) std::memcpy(near_, k.data(), 16);
        else std::memcpy(near_, k.data(), n);
        size_ = n;
    }
    handed hand() const noexcept { return {{near_[0], near_[1]}}; }
    more rest() const noexcept { return {size_, far_}; }
    static std::string whole(const handed& k, const more& m) { return std::string(text(k, m)); }

    // The same for as long as the iterator isn't changed. shown() isn't for several threads at once.
    [[gnu::always_inline]] const std::string& shown() const {
        if (!shown_) shown_ = make({hand(), rest()});
        return *shown_;
    }
    const std::string& shown_to_all() const {
#if defined(__GNUC__) // Clang's library got std::atomic_ref late.
        std::string* s = __atomic_load_n(&shown_, __ATOMIC_ACQUIRE);
        if (s) return *s;
        std::string* const mine = make({hand(), rest()});
        if (__atomic_compare_exchange_n(&shown_, &s, mine, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return *mine;
#else
        std::atomic_ref<std::string*> now(shown_);
        std::string* s = now.load(std::memory_order_acquire);
        if (s) return *s;
        std::string* const mine = make({hand(), rest()});
        if (now.compare_exchange_strong(s, mine)) return *mine;
#endif
        delete mine;
        return *s;
    }

private:
    // Up to 15 characters, compared as two numbers.
    static bool same_near(const handed& a, const handed& b, std::size_t n) noexcept {
        const auto used = [](std::size_t n) { return n >= 8 ? ~std::uint64_t{} : (std::uint64_t{1} << 8 * n) - 1; };
        return !(((a.near[0] ^ b.near[0]) & used(n)) | ((a.near[1] ^ b.near[1]) & used(n > 8 ? n - 8 : 0)));
    }
    [[gnu::noinline]] static std::string* make(const all& k) { return new std::string(text(k.k, k.m)); }
};

template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class fast_table;

// What *it gives for a map: references to the two halves of the element, as from fastmap.
// Before C++23, a pair of two constant references has no common reference with the element, which
// std::ranges asks for. This one has: it turns into a copy of the element, but isn't made from one.
template<class Key, class Mapped>
struct seen_pair : std::pair<const Key&, Mapped&> {
    seen_pair(const Key& k, Mapped& m) noexcept : std::pair<const Key&, Mapped&>(k, m) {}
};
#if VIBES_COMMON_PAIRS
template<class Key, class Mapped>
using halves = std::pair<const Key&, Mapped&>;
#else
template<class Key, class Mapped>
using halves = std::conditional_t<std::is_const_v<Mapped>, seen_pair<Key, Mapped>, std::pair<const Key&, Mapped&>>;
#endif

// Remembers its key and where it last saw it. If elements were erased or the
// table has grown since, it checks that place when it is next used, and looks
// the key up again only if it is no longer there.
template<class Table, bool Const>
class lazy_iterator {
    using key_type = typename Table::key_type;
    static constexpr bool is_map = Table::is_map;

public:
    // A map's iterator returns a pair of references, not a reference to a pair, so it is no more
    // than an input iterator to C++17. For C++20 it is a forward iterator.
    using iterator_category = std::conditional_t<is_map, std::input_iterator_tag, std::forward_iterator_tag>;
    using iterator_concept = std::forward_iterator_tag;
    using value_type = typename Table::value_type;
    using difference_type = std::ptrdiff_t;
    using mapped = std::conditional_t<Const, const typename Table::mapped, typename Table::mapped>;
    using reference = std::conditional_t<is_map, halves<key_type, mapped>, const key_type&>;
    struct arrow {
        const key_type& first;
        mapped& second;
        const arrow* operator->() const noexcept { return this; }
    };
    using pointer = std::conditional_t<is_map, arrow, const key_type*>;

    lazy_iterator() = default;
    template<bool C> requires (Const && !C)
    lazy_iterator(const lazy_iterator<Table, C>& o) : table_(o.table_), pos_(o.pos_), changes_(o.changes_), at_(o.at_), key_(o.key_) {}

    // The iterator's own copy of the key, for as long as the iterator lives and isn't changed.
    const key_type& key() const noexcept(!text) {
        if constexpr (text) return key_.shown_to_all();
        else return key_.whole();
    }
    // Refers to the element, until the next change of the container. If the element has been
    // erased, a map's iterator throws std::out_of_range, and a set's gives its own copy of the key.
    [[gnu::always_inline]] reference operator*() const {
        if constexpr (!is_map) {
            if (sees()) [[likely]] return table_->key_at(at_);
            const std::size_t now = place();
            if (now == npos) [[unlikely]] return own_key(key_);
            return element(table_, now);
        } else {
            const auto at = here();
            return reference(table_->key_at(at), table_->value_at(at));
        }
    }
    pointer operator->() const {
        if constexpr (!is_map) return std::addressof(**this);
        else {
            const auto at = here();
            return arrow{table_->key_at(at), table_->value_at(at)};
        }
    }

    // If the key was erased, this goes on from where it was. If the table has
    // also grown since, that place is lost and the result is end(). Growth
    // changes the order, so a loop that inserts may skip or repeat elements.
    [[gnu::always_inline]] lazy_iterator& operator++() {
        if (sees()) [[likely]] {
            landed on{pos_, at_};
            if (table_->step(on.at, on.pos)) [[likely]] sit(on);
            else if (table_->steps_reach_all()) [[likely]] pos_ = npos;
            else land(further(table_, pos_));
        } else {
            land(after_changes(table_, pos_, changes_, whole_key{key_.hand(), key_.rest()}));
            changes_ = table_->changes_.n;
        }
        return *this;
    }
    lazy_iterator operator++(int) { lazy_iterator old = *this; ++*this; return old; }

    friend bool operator==(const lazy_iterator& a, const lazy_iterator& b) { return a.is_at(b); }
    template<bool C> requires (C && !Const)
    friend bool operator==(const lazy_iterator& a, const lazy_iterator<Table, C>& b) { return a.is_at(b); }

private:
    template<class, class, class, class, class> friend class fast_table;
    template<class, bool> friend class lazy_iterator;
    using kept = kept_key<key_type>;
    static constexpr bool text = std::is_same_v<key_type, std::string>;

    [[gnu::always_inline]] lazy_iterator(const Table* t, const typename Table::landed& on) : table_(t) {
        land(on);
        changes_ = t->changes_.n; // Last, so that GCC sees in a loop that nothing has changed.
    }
    template<bool C>
    lazy_iterator(const lazy_iterator<Table, C>& o, int) : table_(o.table_), pos_(o.pos_), changes_(o.changes_), at_(o.at_), key_(o.key_) {}
    template<class At>
    lazy_iterator(const Table* t, std::size_t pos, const At& at) : table_(t), pos_(pos), changes_(t->changes_.n), key_(t->key_at(at)) {
        if constexpr (std::is_same_v<At, typename Table::seen_spot>) at_ = at;
    }
    using landed = typename Table::landed;
    // Whether at_ is still where the element is. If elements aren't in the table, it can also be missing.
    bool sees() const noexcept { return (Table::inside || at_) && changes_ == table_->changes_.n; }
    [[gnu::always_inline]] void sit(const landed& on) {
        key_.take(table_->key_at(on.at)); // First, because it can throw.
        at_ = on.at;
        pos_ = on.pos;
#if defined(__GNUC__)
        if (on.pos == npos) __builtin_unreachable(); // Or a loop would ask again whether this is the end.
#endif
    }
    [[gnu::always_inline]] void land(const landed& on) {
        if (on.pos != npos) [[likely]] sit(on);
        else pos_ = npos;
    }
    template<bool C>
    bool is_at(const lazy_iterator<Table, C>& o) const {
        if (pos_ == npos || o.pos_ == npos) return pos_ == o.pos_;
        if (changes_ == o.changes_) return pos_ == o.pos_;
        return same_key(table_, key_.hand(), key_.rest(), o.key_.hand(), o.key_.rest());
    }
    // Where the element is now, or npos.
    [[gnu::always_inline]] std::size_t place() const {
        if (changes_ == table_->changes_.n) [[likely]] return pos_;
        return place_of(table_, pos_, whole_key{key_.hand(), key_.rest()});
    }
    // The rare steps of a loop are calls that get copies of what they need. If they got the address of the
    // iterator, compilers would keep it in memory, and every step would wait for what the last one wrote.
    using handed_key = typename kept::handed;
    using more = typename kept::more;
    // For the rare branches of loops, by reference. As arguments, the halves would take registers from the loop.
    struct whole_key {
        handed_key k;
        [[no_unique_address]] more m;
    };
    template<class Equal> // Whether equal means the same text, so that nobody needs a std::string for it.
    static constexpr bool same_text = text && (std::is_same_v<Equal, std::equal_to<key_type>> || std::is_same_v<Equal, std::equal_to<>>);
    [[gnu::noinline]] static bool same_key(const Table* t, handed_key a, more am, handed_key b, more bm) {
        if constexpr (same_text<std::remove_cvref_t<decltype(t->equal())>>) return kept::same(a, am, b, bm);
        else return t->equal()(kept::whole(a, am), kept::whole(b, bm));
    }
    [[gnu::noinline]] static std::size_t place_now(const Table* t, std::size_t pos, handed_key k, more m) {
        constexpr bool texts = same_text<std::remove_cvref_t<decltype(t->equal())>>;
        if constexpr (texts) if (t->holds(pos) && kept::same(k, m, t->key_at(t->seen_at(pos)))) return t->usual(pos);
        if constexpr (requires { t->position_of_text(std::string_view()); }) return t->position_of_text(kept::text(k, m));
        else {
            const auto& whole = kept::whole(k, m);
            if constexpr (!texts) if (t->holds(pos) && t->equal()(t->key_at(t->seen_at(pos)), whole)) return t->usual(pos);
            return t->position_of(whole);
        }
    }
    [[gnu::noinline]] static std::size_t place_of(const Table* t, std::size_t pos, const whole_key& k) { return place_now(t, pos, k.k, k.m); }
    [[gnu::noinline, gnu::pure]] static landed further(const Table* t, std::size_t pos) noexcept { return t->land_at(t->next(pos)); }
    // The next element if the container may have changed since the iterator last looked.
    [[gnu::noinline]] static landed after_changes(const Table* t, std::size_t pos, std::uint64_t changes, const whole_key& k) {
        if (changes != t->changes_.n) {
            const std::size_t now = place_now(t, pos, k.k, k.m);
            if (now != npos) pos = now;
            else if ((changes ^ t->changes_.n) >= change_count::one_move) return {};
        }
        return further(t, pos);
    }
    // Calls, or GCC would warn that `const auto& k = *s.find(x)` may refer to the iterator's own key. Not marked
    // as cold, because GCC would then put whole loops where it keeps code that hardly ever runs.
#if defined(__GNUC__) && !defined(__clang__)
    [[gnu::noinline]]
#endif
    static const key_type& own_key(const kept& k) { return k.shown(); }
#if defined(__GNUC__) && !defined(__clang__)
    [[gnu::noinline]]
#endif
    static const key_type& element(const Table* t, std::size_t pos) { return t->key_at(t->seen_at(pos)); }
    typename Table::seen_spot here() const {
        if (sees()) [[likely]] return at_;
        const std::size_t pos = place();
        if (pos == npos) [[unlikely]] ::vibes::detail::fail<std::out_of_range>("vibes: the element was erased");
        return table_->seen_at(pos);
    }

    const Table* table_ = nullptr;
    std::size_t pos_ = npos;
    std::uint64_t changes_ = 0;
    typename Table::seen_spot at_{}; // The element, while the count is the same. May be missing.
    kept key_;
};

template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class fast_table : public flat_table<Key, Mapped, Hash, Equal, Allocator> {
    using base = flat_table<Key, Mapped, Hash, Equal, Allocator>;
    using base::is_map;
    template<class, bool> friend class lazy_iterator;

public:
    using typename base::value_type;
    using typename base::size_type;
    using const_iterator = lazy_iterator<fast_table, true>;
    using iterator = std::conditional_t<is_map, lazy_iterator<fast_table, false>, const_iterator>;
    using difference_type = std::ptrdiff_t;
    using reference = typename iterator::reference;
    using const_reference = typename const_iterator::reference;
    using pointer = typename iterator::pointer;
    using const_pointer = typename const_iterator::pointer;

    using base::base;
    fast_table() = default;
    fast_table(std::initializer_list<value_type> values, size_type n = 0, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : fast_table(values.begin(), values.end(), n, hash, equal, alloc) {}
    fast_table(std::initializer_list<value_type> values, size_type n, const Allocator& alloc) : fast_table(values, n, Hash(), Equal(), alloc) {}
    fast_table(std::initializer_list<value_type> values, size_type n, const Hash& hash, const Allocator& alloc) : fast_table(values, n, hash, Equal(), alloc) {}
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    fast_table(I first, I last, size_type n = 0, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : base(n, hash, equal, alloc) { insert(first, last); }
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    fast_table(I first, I last, size_type n, const Allocator& alloc) : fast_table(first, last, n, Hash(), Equal(), alloc) {}
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    fast_table(I first, I last, size_type n, const Hash& hash, const Allocator& alloc) : fast_table(first, last, n, hash, Equal(), alloc) {}
    fast_table& operator=(std::initializer_list<value_type> values) {
        this->clear();
        insert(values);
        return *this;
    }

    [[gnu::always_inline]] iterator begin() { return iterator(this, this->first()); }
    [[gnu::always_inline]] const_iterator begin() const { return const_iterator(this, this->first()); }
    iterator end() { return iterator(); }
    const_iterator end() const { return const_iterator(); }
    const_iterator cbegin() const { return begin(); }
    const_iterator cend() const { return end(); }

    iterator find(const Key& k) { return found_at<iterator>(this->look(k)); }
    const_iterator find(const Key& k) const { return found_at<const_iterator>(this->look(k)); }
    template<class Q> requires (base::template other_key<Q>) iterator find(const Q& q) { return found_at<iterator>(this->look(q)); }
    template<class Q> requires (base::template other_key<Q>) const_iterator find(const Q& q) const { return found_at<const_iterator>(this->look(q)); }
    std::pair<iterator, iterator> equal_range(const Key& k) { return just(find(k)); }
    std::pair<const_iterator, const_iterator> equal_range(const Key& k) const { return just(find(k)); }
    template<class Q> requires (base::template other_key<Q>) std::pair<iterator, iterator> equal_range(const Q& q) { return just(find(q)); }
    template<class Q> requires (base::template other_key<Q>) std::pair<const_iterator, const_iterator> equal_range(const Q& q) const { return just(find(q)); }

    // These only wrap up what the search returns. GCC sometimes puts the search into them first, and then finds
    // them too large for a loop, which made inserting into maps of integers up to five times as slow.
    [[gnu::always_inline]] std::pair<iterator, bool> insert(const value_type& v) { return at_new(this->put_value(v)); }
    [[gnu::always_inline]] std::pair<iterator, bool> insert(value_type&& v) { return at_new(this->put_value(std::move(v))); }
    template<class P> requires (is_map && std::is_constructible_v<value_type, P&&> && !std::is_same_v<std::remove_cvref_t<P>, value_type>)
    [[gnu::always_inline]] std::pair<iterator, bool> insert(P&& p) { return emplace(std::forward<P>(p)); }
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    void insert(I first, I last) { for (; first != last; ++first) this->put_made(*first); }
    void insert(std::initializer_list<value_type> values) { insert(values.begin(), values.end()); }
    template<class... Args>
    [[gnu::always_inline]] std::pair<iterator, bool> emplace(Args&&... args) { return at_new(this->put_made(std::forward<Args>(args)...)); }
    template<class... Args> requires is_map
    [[gnu::always_inline]] std::pair<iterator, bool> try_emplace(const Key& k, Args&&... args) { return at_new(this->put(k, std::forward<Args>(args)...)); }
    template<class... Args> requires is_map
    [[gnu::always_inline]] std::pair<iterator, bool> try_emplace(Key&& k, Args&&... args) { return at_new(this->put(std::move(k), std::forward<Args>(args)...)); }
    template<class M> requires is_map
    [[gnu::always_inline]] std::pair<iterator, bool> insert_or_assign(const Key& k, M&& m) { return assigned<std::pair<iterator, bool>>(k, std::forward<M>(m)); }
    template<class M> requires is_map
    [[gnu::always_inline]] std::pair<iterator, bool> insert_or_assign(Key&& k, M&& m) { return assigned<std::pair<iterator, bool>>(std::move(k), std::forward<M>(m)); }

    // With a hint, which a hash table has no use for.
    iterator insert(const const_iterator&, const value_type& v) { return seen_now(this->put_value(v)); }
    iterator insert(const const_iterator&, value_type&& v) { return seen_now(this->put_value(std::move(v))); }
    template<class P> requires (is_map && std::is_constructible_v<value_type, P&&> && !std::is_same_v<std::remove_cvref_t<P>, value_type>)
    iterator insert(const const_iterator&, P&& p) { return seen_now(this->put_made(std::forward<P>(p))); }
    template<class... Args>
    iterator emplace_hint(const const_iterator&, Args&&... args) { return seen_now(this->put_made(std::forward<Args>(args)...)); }
    template<class... Args> requires is_map
    iterator try_emplace(const const_iterator&, const Key& k, Args&&... args) { return seen_now(this->put(k, std::forward<Args>(args)...)); }
    template<class... Args> requires is_map
    iterator try_emplace(const const_iterator&, Key&& k, Args&&... args) { return seen_now(this->put(std::move(k), std::forward<Args>(args)...)); }
    template<class M> requires is_map
    iterator insert_or_assign(const const_iterator&, const Key& k, M&& m) { return assigned<iterator>(k, std::forward<M>(m)); }
    template<class M> requires is_map
    iterator insert_or_assign(const const_iterator&, Key&& k, M&& m) { return assigned<iterator>(std::move(k), std::forward<M>(m)); }

    using base::erase;
    // Returns the element after it. Does nothing if it is already gone.
    iterator erase(const iterator& it) { return erase_seen(it); }
    iterator erase(const const_iterator& it) requires is_map { return erase_seen(it); }
    iterator erase(const const_iterator& first, const const_iterator& last) {
        iterator at = as_mutable(first);
        while (at != last) at = erase(at);
        return at;
    }

    friend void swap(fast_table& a, fast_table& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    template<class I>
    static std::pair<I, I> just(I it) {
        I after = it;
        if (it != I()) ++after;
        return {std::move(it), std::move(after)};
    }
    template<class I>
    I found_at(const typename base::place_and_hash& e) const { return e.at ? I(this, this->position(e.at, e.hash), e.at) : I(); }
    // Only the container itself may do this.
    static iterator as_mutable(const const_iterator& it) {
        if constexpr (!is_map) return it;
        else return iterator(it, 0);
    }
    template<class I>
    iterator erase_seen(const I& it) {
        const std::size_t pos = it.place();
        if (pos == npos) {
            I after = it;
            if constexpr (std::is_same_v<I, iterator>) return ++after; // Not `return after`, or GCC would work out the result even if nobody uses it.
            else return as_mutable(++after);
        }
        return erase_seen_at(this->key_at(this->seen_at(pos)), pos);
    }
    // On its own, because GCC builds a result in its place only if a function always returns the same variable.
    iterator erase_seen_at(const Key& k, std::size_t pos) {
        iterator after(this, this->land_at(this->next(pos))); // First, because it copies a key, which can throw.
        base::erase(k);
        after.changes_ = this->changes_.n;
        return after;
    }
    // Lets a pair make its iterator right where it is kept. Moving a short text costs a call with Clang.
    template<class F>
    struct in_place {
        const F& f;
        operator iterator() const { return f(); }
    };
    // An iterator copies the key, which can throw. A new element is then taken out again, as if it had never been added.
    template<class R>
    R made_new(const typename base::placed& at) const {
        const auto make = [&] { return iterator(this, this->position(at.first, at.hash), at.first); };
        if constexpr (std::is_same_v<R, iterator>) return make();
        else return R(in_place<decltype(make)>{make}, at.second); // Clang 16 cannot work out the type.
    }
    // Compilers remove the copy of a short text if nobody uses the iterator, but not if it has to be watched.
    bool copies_quietly(const typename base::placed& at) const noexcept {
        if constexpr (std::is_same_v<Key, std::string>) return this->key_at(at.first).size() <= 15;
        else return std::is_nothrow_copy_constructible_v<Key>;
    }
    template<class R>
#if defined(__GNUC__)
    [[gnu::noinline]]
#endif
    R made_or_undone(const typename base::placed& at) {
        struct undo {
            fast_table& table;
            const typename base::placed& at;
            bool wanted;
            ~undo() { if (wanted) table.erase_at(at.first, at.hash); }
        } if_it_throws{*this, at, at.second};
        R made = made_new<R>(at);
        if_it_throws.wanted = false;
        return made;
    }
    template<class R>
    [[gnu::always_inline]] R handed(const typename base::placed& at) {
        if (copies_quietly(at)) [[likely]] return made_new<R>(at);
        return made_or_undone<R>(at);
    }
    // An old element takes its value after the iterator is there, for the same reason.
    // A function of its own, because GCC would copy the result once more if there were another return.
    template<class R, class M>
#if defined(__GNUC__)
    [[gnu::noinline]]
#endif
    R made_then_assigned(const typename base::placed& at, M&& m) {
        R made = made_new<R>(at);
        this->value_at(at.first) = std::forward<M>(m);
        return made;
    }
    template<class R, class K, class M>
    [[gnu::always_inline]] R assigned(K&& k, M&& m) {
        const auto at = this->put(std::forward<K>(k), std::forward<M>(m));
        if (at.second) return handed<R>(at);
        if (!copies_quietly(at)) [[unlikely]] return made_then_assigned<R>(at, std::forward<M>(m));
        this->value_at(at.first) = std::forward<M>(m);
        return made_new<R>(at);
    }
    [[gnu::always_inline]] std::pair<iterator, bool> at_new(const typename base::placed& at) { return handed<std::pair<iterator, bool>>(at); }
    [[gnu::always_inline]] iterator seen_now(const typename base::placed& at) { return handed<iterator>(at); }
};

} // namespace detail::hashing

// Hash containers that give up the standard's promise that elements never move.
// Elements sit in the table itself, so that a search needs fewer steps through
// memory. What get(), at() and operator[] hand out is good only until the next
// insertion, erasure or reserve().
//
// The iterators of the fast ones stay usable while the container changes, because
// each one holds a copy of its key. As in std, *it refers to the element, but
// also only until the next insertion, erasure or reserve(). For a map, *it is a
// pair of references. So `auto e = *it` is no copy, and value_of(*it) is one.
//
// Keys and values must not change the container from their own constructors or
// destructors. vibes::unordered_set and unordered_map allow that.
template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>, class Allocator = std::allocator<Key>>
using fast_unordered_set = detail::hashing::fast_table<Key, void, Hash, Equal, Allocator>;

template<class Key, class Mapped, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>,
         class Allocator = std::allocator<std::pair<const Key, Mapped>>>
using fast_unordered_map = detail::hashing::fast_table<Key, Mapped, Hash, Equal, Allocator>;

// The same tables without iterators: contains, get and for_each instead.
template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>, class Allocator = std::allocator<Key>>
using fastfast_unordered_set = detail::hashing::fastfast_table<Key, void, Hash, Equal, Allocator>;

template<class Key, class Mapped, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>,
         class Allocator = std::allocator<std::pair<const Key, Mapped>>>
using fastfast_unordered_map = detail::hashing::fastfast_table<Key, Mapped, Hash, Equal, Allocator>;

} // namespace vibes

// So that std::views::keys and values take a seen_pair. Those of libc++ take only pairs of std itself, so
// with it they don't work on a const map before C++23.
template<class Key, class Mapped>
struct std::tuple_size<vibes::detail::hashing::seen_pair<Key, Mapped>> : std::integral_constant<std::size_t, 2> {};
template<std::size_t I, class Key, class Mapped>
struct std::tuple_element<I, vibes::detail::hashing::seen_pair<Key, Mapped>> : std::tuple_element<I, std::pair<const Key&, Mapped&>> {};
