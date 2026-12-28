#pragma once

#include "detail/found.hpp"
#include "detail/hash_table.hpp"

#include <initializer_list>
#include <iterator>
#include <limits>
#include <optional>
#include <stdexcept>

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

// Everything the fast and fastfast containers share. Keys and values sit in the
// table itself and move when it grows.
template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class flat_table : public flat_types<Key, Mapped> {
protected:
    using types = flat_types<Key, Mapped>;
    using types::is_map;
    static constexpr bool keeps_keys = plain_key<Key, Hash, Equal>;
    using cell = flat_cell<Key, Mapped>;
    using index = table<std::conditional_t<keeps_keys, key_groups<Key, Mapped>, tag_groups<cell>>>;
    using alloc_traits = std::allocator_traits<Allocator>;
    // Some allocators want to see every construction and destruction.
    static constexpr bool plain_allocator = !requires(Allocator& a, char* c) { a.construct(c); } && !requires(Allocator& a, char* c) { a.destroy(c); };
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
    explicit flat_table(const Allocator& alloc) : alloc_(alloc) {}

    flat_table(const flat_table& o)
        : flat_table(0, o.hash_, o.equal_, alloc_traits::select_on_container_copy_construction(o.alloc_)) { copy_cells(o); }
    flat_table(flat_table&& o) noexcept(std::is_nothrow_copy_constructible_v<Hash> && std::is_nothrow_copy_constructible_v<Equal>)
        : hash_(o.hash_), equal_(o.equal_), alloc_(std::move(o.alloc_)), index_(std::exchange(o.index_, {})) { o.moved(); }
    ~flat_table() { destroy(); }

    flat_table& operator=(const flat_table& o) {
        if (this == std::addressof(o)) return *this;
        destroy();
        if constexpr (alloc_traits::propagate_on_container_copy_assignment::value) alloc_ = o.alloc_;
        hash_ = o.hash_;
        equal_ = o.equal_;
        copy_cells(o);
        return *this;
    }
    flat_table& operator=(flat_table&& o) noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_move_assignable_v<Hash> &&
                                                   std::is_nothrow_move_assignable_v<Equal>) {
        if (this == std::addressof(o)) return *this;
        destroy();
        hash_ = std::move(o.hash_);
        equal_ = std::move(o.equal_);
        if constexpr (alloc_traits::propagate_on_container_move_assignment::value) alloc_ = std::move(o.alloc_);
        if (alloc_ == o.alloc_) index_ = std::exchange(o.index_, {});
        else if (!o.empty()) {
            index_.allocate(alloc_, o.index_.cells());
            take_cells(o.index_, o.alloc_);
        }
        o.moved();
        return *this;
    }

    allocator_type get_allocator() const noexcept { return alloc_; }
    hasher hash_function() const { return hash_; }
    key_equal key_eq() const { return equal_; }

    [[nodiscard]] bool empty() const noexcept { return index_.size() == 0; }
    size_type size() const noexcept { return index_.size(); }
    size_type max_size() const noexcept { return static_cast<size_type>(std::numeric_limits<std::ptrdiff_t>::max()) / (2 * sizeof(cell)); }
    // How many elements fit before the next growth.
    size_type capacity() const noexcept { return index_.limit(); }

    // ------------------------------------------------------- lookup

    bool contains(const Key& k) const { return search(k) != npos; }
    size_type count(const Key& k) const { return contains(k); }
    template<class Q> requires other_key<Q> bool contains(const Q& q) const { return search(q) != npos; }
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
    mapped& operator[](const Key& k) requires is_map { return *index_value(put(k).first); }
    mapped& operator[](Key&& k) requires is_map { return *index_value(put(std::move(k)).first); }

    // f(key) for a set, f(key, value) for a map. If f returns a bool, false
    // stops the loop. f must not insert or erase.
    template<class F>
    void for_each(F f) const { index_.for_each([&](std::size_t pos) { return call(f, *this, pos); }); }
    template<class F>
    void for_each(F f) requires is_map { index_.for_each([&](std::size_t pos) { return call(f, *this, pos); }); }

    // ------------------------------------------------------ removal

    size_type erase(const Key& k) { return erase_at(search(k)); }
    template<class Q> requires other_key<Q> size_type erase(const Q& q) { return erase_at(search(q)); }

    // Erases what pred(key) or pred(key, value) accepts.
    template<class Pred>
    friend size_type erase_if(flat_table& t, Pred pred) {
        const size_type before = t.size();
        t.index_.for_each([&](std::size_t pos) { if (call(pred, t, pos)) t.erase_at(pos); });
        return before - t.size();
    }

    void clear() noexcept {
        destroy_cells();
        index_.forget_all();
        moved();
    }

    void reserve(size_type n) { if (n > index_.limit()) rebuild(index::cells_for(n)); }
    void shrink_to_fit() {
        if (empty()) { index_.release(alloc_); moved(); }
        else if (index::cells_for(size()) < index_.cells()) rebuild(index::cells_for(size()));
    }

    void swap(flat_table& o) noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_swappable_v<Hash> && std::is_nothrow_swappable_v<Equal>) {
        using std::swap;
        if constexpr (alloc_traits::propagate_on_container_swap::value) swap(alloc_, o.alloc_);
        swap(hash_, o.hash_);
        swap(equal_, o.equal_);
        swap(index_, o.index_);
        changes_ = o.changes_ = std::max(changes_, o.changes_);
        moved();
        o.moved();
    }

    friend bool operator==(const flat_table& a, const flat_table& b) {
        if (a.size() != b.size()) return false;
        for (std::size_t pos = a.index_.first(); pos != npos; pos = a.index_.next(pos)) {
            const std::size_t other = b.search(a.key_at(pos));
            if (other == npos) return false;
            if constexpr (is_map) { if (!(a.value_at(pos) == b.value_at(other))) return false; }
            else if (!(a.key_at(pos) == b.key_at(other))) return false;
        }
        return true;
    }

protected:
    // Counts erasures in the low half and moves of the whole table in the high
    // half. It only grows, so an iterator can tell that nothing has changed.
    // Insertions that don't grow the table disturb no iterator and don't count.
    static constexpr std::uint64_t one_move = std::uint64_t{1} << 32;
    void moved() noexcept { changes_ += one_move; }

    const Key& key_at(std::size_t pos) const noexcept {
        if constexpr (keeps_keys) return index_.key(pos);
        else return index_.cell(pos)->key;
    }
    mapped& value_at(std::size_t pos) const noexcept requires is_map {
        if constexpr (keeps_keys) return *index_.cell(pos);
        else return index_.cell(pos)->value;
    }

    template<class Q>
    std::size_t search(const Q& q) const { return search(q, hash_with(hash_, q)); }
    template<class Q>
    std::size_t search(const Q& q, std::uint64_t h) const {
        return index_.find(h, q, [&](const auto& c) {
            if constexpr (keeps_keys) return true;
            else return equal_(c.key, q);
        });
    }

    // Finds the key, or adds it with a value made from args.
    template<class K, class... Args>
    std::pair<std::size_t, bool> put(K&& k, Args&&... args) {
        const std::uint64_t h = hash_with(hash_, k);
        if (const std::size_t pos = search(k, h); pos != npos) return {pos, false};
        if (index_.size() >= index_.limit()) [[unlikely]] {
            // The arguments may refer to elements that are about to move.
            cell made(std::forward<K>(k), std::forward<Args>(args)...);
            rebuild(index_.cells_for_one_more());
            if constexpr (is_map) return {add(h, std::move(made.key), std::move(made.value)), true};
            else return {add(h, std::move(made.key)), true};
        }
        return {add(h, std::forward<K>(k), std::forward<Args>(args)...), true};
    }

    size_type erase_at(std::size_t pos) noexcept {
        if (pos == npos) return 0;
        destroy_at(alloc_, index_, pos);
        index_.remove(pos);
        ++changes_;
        return 1;
    }

    template<class V>
    std::pair<std::size_t, bool> put_value(V&& v) {
        if constexpr (is_map) return put(std::forward<V>(v).first, std::forward<V>(v).second);
        else return put(std::forward<V>(v));
    }
    template<class... Args>
    std::pair<std::size_t, bool> put_made(Args&&... args) {
        if constexpr (is_map) {
            if constexpr (starts_with_key<Args...>) return put(std::forward<Args>(args)...);
            else return put_value(std::pair<Key, Mapped>(std::forward<Args>(args)...));
        } else {
            if constexpr (is_key<Args...>) return put(std::forward<Args>(args)...);
            else return put(Key(std::forward<Args>(args)...));
        }
    }
    template<class K, class M>
    std::pair<std::size_t, bool> put_or_assign(K&& k, M&& m) requires is_map {
        const auto at = put(std::forward<K>(k), std::forward<M>(m));
        if (!at.second) value_at(at.first) = std::forward<M>(m);
        return at;
    }

private:
    template<class... Args> static constexpr bool is_key = false;
    template<class A> static constexpr bool is_key<A> = std::is_same_v<std::remove_cvref_t<A>, Key>;
    template<class... Args> static constexpr bool starts_with_key = false;
    template<class A, class B> static constexpr bool starts_with_key<A, B> = is_key<A>;

    found<const Key> key_or_nothing(std::size_t pos) const noexcept { return pos == npos ? nullptr : found<const Key>(key_at(pos)); }
    found<mapped> value_or_nothing(std::size_t pos) const noexcept requires is_map { return pos == npos ? nullptr : found<mapped>(value_at(pos)); }
    mapped* index_value(std::size_t pos) const noexcept requires is_map { return std::addressof(value_at(pos)); }
    static std::size_t existing(std::size_t pos) {
        if (pos == npos) throw std::out_of_range("vibes: no such key");
        return pos;
    }
    template<class F, class Self>
    static decltype(auto) call(F& f, Self& self, std::size_t pos) {
        if constexpr (!is_map) return f(self.key_at(pos));
        else if constexpr (std::is_const_v<Self>) return f(self.key_at(pos), std::as_const(self.value_at(pos)));
        else return f(self.key_at(pos), self.value_at(pos));
    }

    template<class K, class... Args>
    std::size_t add(std::uint64_t h, K&& k, Args&&... args) {
        const std::size_t pos = index_.prepare(h);
        if constexpr (!keeps_keys) {
            alloc_traits::construct(alloc_, index_.cell(pos), std::forward<K>(k), std::forward<Args>(args)...);
            index_.commit(pos, h, index_.cell(pos)->key);
        } else {
            if constexpr (is_map) alloc_traits::construct(alloc_, index_.cell(pos), std::forward<Args>(args)...);
            index_.commit(pos, h, k);
        }
        return pos;
    }

    static void destroy_at(Allocator& alloc, const index& in, std::size_t pos) noexcept {
        if constexpr (!keeps_keys || is_map) alloc_traits::destroy(alloc, in.cell(pos));
    }
    void destroy_cells() noexcept {
        if constexpr (!std::is_trivially_destructible_v<Key> || !std::is_trivially_destructible_v<mapped> || !plain_allocator)
            index_.for_each([&](std::size_t pos) { destroy_at(alloc_, index_, pos); });
    }
    void destroy() noexcept {
        destroy_cells();
        index_.release(alloc_);
        moved();
    }

    void rebuild(std::size_t cells) {
        struct owner {
            index table;
            const Allocator& alloc;
            ~owner() { table.release(alloc); }
        } other{{}, alloc_};
        other.table.allocate(alloc_, cells);
        std::swap(index_, other.table);
        moved();
        take_cells(other.table, alloc_);
    }
    // Moves every cell here from another table, which uses the allocator of. If hashing or moving one throws,
    // all elements of both are lost and both tables are left empty.
    void take_cells(index& from, Allocator& of) {
        std::size_t pos = from.first();
        try {
            for (; pos != npos; pos = from.next(pos)) {
                if constexpr (keeps_keys) {
                    const Key& k = from.key(pos);
                    if constexpr (is_map) add(hash_with(hash_, k), k, std::move(*from.cell(pos)));
                    else add(hash_with(hash_, k), k);
                } else {
                    cell& c = *from.cell(pos);
                    add(hash_with(hash_, c.key), std::move(c));
                }
                destroy_at(of, from, pos);
            }
        } catch (...) {
            for (; pos != npos; pos = from.next(pos)) destroy_at(of, from, pos);
            from.forget_all();
            clear();
            throw;
        }
        from.forget_all();
    }
    void copy_cells(const flat_table& o) {
        if (o.empty()) return;
        index_.allocate(alloc_, o.index_.cells());
        moved();
        if constexpr (std::is_trivially_copyable_v<Key> && std::is_trivially_copyable_v<mapped> && plain_allocator) index_.copy_bytes(o.index_);
        else o.index_.for_each([&](std::size_t pos) {
            const std::uint64_t h = hash_with(hash_, o.key_at(pos));
            if constexpr (keeps_keys) add(h, o.key_at(pos), std::as_const(*o.index_.cell(pos)));
            else add(h, std::as_const(*o.index_.cell(pos)));
        });
    }

protected:
    [[no_unique_address]] Hash hash_;
    [[no_unique_address]] Equal equal_;
    [[no_unique_address]] Allocator alloc_;
    index index_;
    std::uint64_t changes_ = 0;
};

template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class fastfast_table : public flat_table<Key, Mapped, Hash, Equal, Allocator> {
    using base = flat_table<Key, Mapped, Hash, Equal, Allocator>;
    using base::is_map;
    using mapped = typename base::mapped;

public:
    using typename base::value_type;
    using base::base;
    fastfast_table() = default;
    fastfast_table(std::initializer_list<value_type> values) : fastfast_table(values.begin(), values.end()) {}
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    fastfast_table(I first, I last) { insert(first, last); }

    // Another name for get().
    auto find(const Key& k) { return this->get(k); }
    auto find(const Key& k) const { return this->get(k); }
    template<class Q> requires (base::template other_key<Q>) auto find(const Q& q) { return this->get(q); }
    template<class Q> requires (base::template other_key<Q>) auto find(const Q& q) const { return this->get(q); }

    // All of these return true if they added an element.
    bool insert(const value_type& v) { return this->put_value(v).second; }
    bool insert(value_type&& v) { return this->put_value(std::move(v)).second; }
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    void insert(I first, I last) { for (; first != last; ++first) this->put_value(*first); }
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
    std::pair<found<mapped>, bool> value_and_new(std::pair<std::size_t, bool> at) const noexcept requires is_map {
        return {found<mapped>(this->value_at(at.first)), at.second};
    }
};

template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class fast_table;

// Remembers its key and where it last saw it. If elements were erased or the
// table has grown since, it checks that place when it is next used, and looks
// the key up again only if it is no longer there.
template<class Table>
class lazy_iterator {
    using key_type = typename Table::key_type;
    static constexpr bool is_map = Table::is_map;

public:
    // It returns values, so it is no more than an input iterator to C++17. For
    // C++20 it is a forward iterator.
    using iterator_category = std::input_iterator_tag;
    using iterator_concept = std::forward_iterator_tag;
    using value_type = typename Table::value_type;
    using difference_type = std::ptrdiff_t;
    using reference = value_type;
    // The key is the iterator's own copy, so only a map's value is copied.
    struct arrow {
        const key_type& first;
        typename Table::mapped second;
        const arrow* operator->() const noexcept { return this; }
    };
    using pointer = std::conditional_t<is_map, arrow, const key_type*>;

    lazy_iterator() = default;

    const key_type& key() const noexcept {
        if constexpr (plain) return key_;
        else return *key_;
    }
    // A copy of the element. Throws std::out_of_range if it is a map's and it
    // has been erased. A set's key is right here and needs no look at the table.
    reference operator*() const {
        if constexpr (!is_map) return key();
        else return reference(key(), table_->value_at(current()));
    }
    pointer operator->() const {
        if constexpr (!is_map) return std::addressof(key());
        else return arrow{key(), table_->value_at(current())};
    }

    // If the key was erased, this goes on from where it was. If the table has
    // also grown since, that place is lost and the result is end(). Growth
    // changes the order, so a loop that inserts may skip or repeat elements.
    lazy_iterator& operator++() {
        std::size_t pos = pos_;
        if (changes_ != table_->changes_) [[unlikely]] {
            pos = place();
            if (pos == npos) {
                if ((changes_ ^ table_->changes_) >= Table::one_move) return *this = lazy_iterator();
                pos = pos_;
            }
        }
        go(table_->index_.next(pos));
        return *this;
    }
    lazy_iterator operator++(int) { lazy_iterator old = *this; ++*this; return old; }

    friend bool operator==(const lazy_iterator& a, const lazy_iterator& b) {
        if (a.pos_ == npos || b.pos_ == npos) return a.pos_ == b.pos_;
        if (a.changes_ == b.changes_) return a.pos_ == b.pos_;
        return a.table_->equal_(a.key(), b.key());
    }

private:
    template<class, class, class, class, class> friend class fast_table;
    static constexpr bool plain = std::is_trivially_copyable_v<key_type> && std::is_default_constructible_v<key_type>;

    lazy_iterator(const Table* t, std::size_t pos) : table_(t) { go(pos); }
    void go(std::size_t pos) {
        pos_ = pos;
        changes_ = table_->changes_;
        if (pos != npos) key_ = table_->key_at(pos);
    }
    // Where the element is now, or npos.
    std::size_t place() const {
        if (changes_ == table_->changes_) [[likely]] return pos_;
        if (table_->index_.holds(pos_) && table_->equal_(table_->key_at(pos_), key())) return pos_;
        return table_->search(key());
    }
    std::size_t current() const {
        const std::size_t pos = place();
        if (pos == npos) [[unlikely]] throw std::out_of_range("vibes: the element was erased");
        return pos;
    }

    const Table* table_ = nullptr;
    std::size_t pos_ = npos;
    std::uint64_t changes_ = 0;
    std::conditional_t<plain, key_type, std::optional<key_type>> key_{};
};

template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class fast_table : public flat_table<Key, Mapped, Hash, Equal, Allocator> {
    using base = flat_table<Key, Mapped, Hash, Equal, Allocator>;
    using base::is_map;
    friend class lazy_iterator<fast_table>;

    template<class Q>
    static constexpr bool other_key = base::template other_key<Q>;

public:
    using typename base::value_type;
    using typename base::size_type;
    using iterator = lazy_iterator<fast_table>;
    using const_iterator = iterator;
    using difference_type = std::ptrdiff_t;

    using base::base;
    fast_table() = default;
    fast_table(std::initializer_list<value_type> values) : fast_table(values.begin(), values.end()) {}
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    fast_table(I first, I last) { insert(first, last); }

    iterator begin() const { return iterator(this, this->empty() ? npos : this->index_.first()); }
    iterator end() const { return iterator(); }
    iterator cbegin() const { return begin(); }
    iterator cend() const { return end(); }

    iterator find(const Key& k) const { return iterator(this, this->search(k)); }
    template<class Q> requires other_key<Q> iterator find(const Q& q) const { return iterator(this, this->search(q)); }

    std::pair<iterator, bool> insert(const value_type& v) { return at_new(this->put_value(v)); }
    std::pair<iterator, bool> insert(value_type&& v) { return at_new(this->put_value(std::move(v))); }
    template<class I> requires requires { typename std::iterator_traits<I>::iterator_category; }
    void insert(I first, I last) { for (; first != last; ++first) this->put_value(*first); }
    template<class... Args>
    std::pair<iterator, bool> emplace(Args&&... args) { return at_new(this->put_made(std::forward<Args>(args)...)); }
    template<class... Args> requires is_map
    std::pair<iterator, bool> try_emplace(const Key& k, Args&&... args) { return at_new(this->put(k, std::forward<Args>(args)...)); }
    template<class... Args> requires is_map
    std::pair<iterator, bool> try_emplace(Key&& k, Args&&... args) { return at_new(this->put(std::move(k), std::forward<Args>(args)...)); }
    template<class M> requires is_map
    std::pair<iterator, bool> insert_or_assign(const Key& k, M&& m) { return at_new(this->put_or_assign(k, std::forward<M>(m))); }
    template<class M> requires is_map
    std::pair<iterator, bool> insert_or_assign(Key&& k, M&& m) { return at_new(this->put_or_assign(std::move(k), std::forward<M>(m))); }

    using base::erase;
    // Returns the element after it. Does nothing if it is already gone.
    iterator erase(const iterator& it) {
        const std::size_t pos = it.place();
        if (pos == npos) {
            iterator after = it;
            return ++after;
        }
        const std::size_t next = this->index_.next(pos);
        this->erase_at(pos);
        return iterator(this, next);
    }
    iterator erase(iterator first, const iterator& last) {
        while (first != last) first = erase(first);
        return first;
    }

    friend void swap(fast_table& a, fast_table& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

private:
    std::pair<iterator, bool> at_new(std::pair<std::size_t, bool> at) const { return {iterator(this, at.first), at.second}; }
};

} // namespace detail::hashing

// Hash containers that give up the standard's promise that elements never move.
// Elements sit in the table itself, so that a search needs fewer steps through
// memory. What get(), at() and operator[] hand out is good only until the next
// insertion, erasure or reserve().
//
// The iterators of the fast ones stay usable while the container changes, but
// they return copies, never references, and each one holds a copy of its key.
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
