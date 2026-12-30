#pragma once

// The end of ../unordered.hpp, which includes this: tables that take equal keys.
namespace vibes {
namespace detail::hashing {

// All elements are in one list, those with equal keys side by side.
struct in_list {
    in_list* next;
    std::uintptr_t back; // The one before, plus 1 if this is the first with its key.
};
template<bool> struct hash_in_list : in_list { std::uint64_t hash; };
template<> struct hash_in_list<false> : in_list {};

template<class Value, bool SavesHash, class Allocator>
struct multi_element : hash_in_list<SavesHash> {
    static constexpr bool busy = element<Value, SavesHash, Allocator>::busy; // See there.
    union { Value value; };
    multi_element() noexcept {}
    ~multi_element() {}

    static constexpr std::size_t offset() noexcept { // Of the value.
        return (sizeof(hash_in_list<SavesHash>) + alignof(Value) - 1) / alignof(Value) * alignof(Value);
    }
    static multi_element* of(void* v) noexcept { return reinterpret_cast<multi_element*>(static_cast<std::byte*>(v) - offset()); }
    multi_element* after() const noexcept { return static_cast<multi_element*>(this->next); }
    multi_element* before() const noexcept { return static_cast<multi_element*>(reinterpret_cast<in_list*>(this->back & ~std::uintptr_t{1})); }
    bool leads() const noexcept { return this->back & 1; }
    void set_before(multi_element* e, bool leads) noexcept { this->back = reinterpret_cast<std::uintptr_t>(static_cast<in_list*>(e)) | std::uintptr_t{leads}; }
    // The first with another key. The next elements are loaded one after the other, as in std.
    multi_element* after_equal() const noexcept {
        multi_element* e = after();
        while (e && !e->leads()) e = e->after();
        return e;
    }
};

template<class Value, bool SavesHash, class Allocator>
struct VIBES_SHARED multi_nodes { // As hash_nodes.
    using element = hashing::element<Value, false, Allocator>;
    static const void* code() noexcept;
};

// Memory for the elements, in blocks of growing size. Places of erased elements are used
// again, but the blocks go back to the allocator only when the container is cleared.
template<class Element, class Lone, class Nodes>
class multi_pool {
    void* newest_ = nullptr; // Each block starts with the address of the one before, and how many places all have up to here.
    in_list* free_ = nullptr;
    std::byte* fresh_ = nullptr; // Places in the newest block that nobody has used yet.
    std::byte* end_ = nullptr;

    template<class A>
    const auto* code() const noexcept { return reinterpret_cast<const alone_code<A>*>(reinterpret_cast<std::uintptr_t>(newest_) - 1); }
    template<class A>
    [[gnu::noinline]] void grow(const A& alloc, std::size_t n) {
        if (!newest_) if (const void* c = nodes::wanted_code<Nodes>()) [[unlikely]] be_alone(c);
        if (alone()) [[unlikely]] return put_back(code<A>()->add(alloc));
        constexpr std::size_t align = std::max(alignof(Element), std::size_t{16});
        n = std::min(n, most());
        void* const b = hashing::allocate(alloc, align + n * sizeof(Element), align);
        while (fresh_ != end_) put_back(fresh()); // The allocator has used the container.
        const std::size_t all = n + places();
        ::new (b) void*(newest_);
        ::new (static_cast<std::byte*>(b) + sizeof(void*)) std::size_t(all);
        newest_ = b;
        fresh_ = static_cast<std::byte*>(b) + align;
        end_ = fresh_ + n * sizeof(Element);
    }
    std::byte* first_place() const noexcept { return static_cast<std::byte*>(newest_) + std::max(alignof(Element), std::size_t{16}); }
    void put_back(void* e) noexcept { free_ = ::new (e) in_list{free_, 0}; }
    void* fresh() noexcept { return std::exchange(fresh_, fresh_ + sizeof(Element)); }

public:
    // Whether each element has memory of its own, see nodes.hpp. Then newest_ says what the pool
    // does differently, with the lowest bit set.
    bool alone() const noexcept { return reinterpret_cast<std::uintptr_t>(newest_) & 1; }
    void be_alone(const void* code) noexcept { newest_ = reinterpret_cast<void*>(reinterpret_cast<std::uintptr_t>(code) | 1); }
    template<class A>
    struct alignas(8) alone_code {
        Element* (*add)(const A&);
        void (*drop)(const A&, Element*) noexcept;

        static const alone_code* all() noexcept {
            static constexpr alone_code code{
                [](const A& alloc) { return Element::of(Lone::allocate(alloc)); },
                [](const A& alloc, Element* e) noexcept { Lone::free(alloc, std::addressof(e->value)); }};
            return &code;
        }
    };
    bool untouched() const noexcept { return !newest_; }

    // size() says how many elements to make room for, if that takes a new block.
    template<class A, class Size>
    [[gnu::always_inline]] Element* take(const A& alloc, Size size) {
        if (!free_ && fresh_ == end_) [[unlikely]] grow(alloc, size());
        void* const p = free_ ? static_cast<void*>(std::exchange(free_, free_->next)) : fresh();
        return ::new (p) Element;
    }
    template<class A>
    [[gnu::always_inline]] void give(const A& alloc, Element* e) noexcept {
        if (alone()) [[unlikely]] return code<A>()->drop(alloc, e);
        put_back(e);
    }
    // The elements must be gone already, and with alone() even their memory.
    template<class A>
    void release(const A& alloc) noexcept {
        if (!alone()) while (newest_) hashing::deallocate(alloc, std::exchange(newest_, *static_cast<void**>(newest_)));
        *this = multi_pool();
    }
    template<class A>
    void drop(const A& alloc, Element* e) const noexcept { code<A>()->drop(alloc, e); }
    // For how many elements there is memory. Not if alone().
    std::size_t places() const noexcept { return newest_ ? *reinterpret_cast<const std::size_t*>(static_cast<const std::byte*>(newest_) + sizeof(void*)) : 0; }
    // Functions, because MSVC computes constants at once, and an element can still be incomplete then.
    static constexpr std::size_t most() noexcept { return std::max<std::size_t>(1, 32 * 1024 / sizeof(Element)); } // In a block.
    // Places for n elements one after the other, which must fit into a block, or null. Empty means that no
    // place is used. Then the only block is used again, and more than one go back to the allocator.
    template<bool Empty, class A>
    [[gnu::always_inline]] Element* row(const A& alloc, std::size_t n) {
        if constexpr (Empty) if (newest_) {
            if (*static_cast<void**>(newest_) || places() < n) release(alloc);
            else free_ = nullptr, fresh_ = first_place();
        }
        if (static_cast<std::size_t>(end_ - fresh_) < n * sizeof(Element)) {
            if (newest_) return nullptr;
            grow(alloc, n);
        }
        return reinterpret_cast<Element*>(std::exchange(fresh_, fresh_ + n * sizeof(Element)));
    }
};
template<class Value, bool SavesHash, class Allocator>
const void* multi_nodes<Value, SavesHash, Allocator>::code() noexcept {
    return multi_pool<multi_element<Value, SavesHash, Allocator>, lone<Value, Allocator>, multi_nodes>::template alone_code<Allocator>::all();
}

template<class Value, class Element>
class multi_iterator {
public:
    using iterator_category = std::forward_iterator_tag;
    using value_type = std::remove_const_t<Value>;
    using difference_type = std::ptrdiff_t;
    using pointer = Value*;
    using reference = Value&;

    multi_iterator() = default;
    template<class Other> requires (std::is_const_v<Value> && std::is_same_v<Other, std::remove_const_t<Value>>)
    multi_iterator(const multi_iterator<Other, Element>& o) noexcept : at_(o.at_) {}

    reference operator*() const noexcept { return at_->value; }
    pointer operator->() const noexcept { return std::addressof(at_->value); }
    multi_iterator& operator++() noexcept {
        at_ = at_->after();
        return *this;
    }
    multi_iterator operator++(int) noexcept { return multi_iterator(std::exchange(at_, at_->after())); }
    friend bool operator==(const multi_iterator& a, const multi_iterator& b) noexcept { return a.at_ == b.at_; }

private:
    template<class, class> friend class multi_iterator;
    template<class, class, class, class, class> friend class multi_table;
    explicit multi_iterator(Element* e) noexcept : at_(e) {}
    Element* at_ = nullptr;
};

// The table has a pointer to the first element of each key. New elements go in front of
// those with the same key, as in libstdc++, and to the end of the list if there are none.
// So it takes one search to insert, however many equal keys there are.
template<class Key, class Mapped, class Hash, class Equal, class Allocator>
class multi_table : public stable_types<Key, Mapped> {
    using types = stable_types<Key, Mapped>;
    using types::is_map;
    using value = typename types::value_type;

    static constexpr bool keeps_keys = plain_key<Key, Hash, Equal>;
    // Up to so many elements are found by going through the list. index_ then has no memory and just counts them.
    static constexpr std::size_t most_unplaced = VIBES_MOST_WITHOUT_HASH;
    static constexpr bool only_keys = keys_suffice<Key, Hash, Equal>;
    static constexpr bool saves_hash = hashing::saves_hash<Key, Hash, Equal>;

    using element = multi_element<value, saves_hash, Allocator>;
    using lone = hashing::lone<value, Allocator>;
    using nodes_kind = multi_nodes<value, saves_hash, Allocator>;
    // Its size is the number of elements, which is at least the number of cells in use. So a table
    // grows as std's does, and size() is never above bucket_count().
    using index = table<std::conditional_t<keeps_keys, key_groups<Key, element*>, tag_groups<element*>>>;
    using alloc_traits = std::allocator_traits<Allocator>;

    template<class Q>
    static constexpr bool other_key = !keeps_keys && transparent<Hash> && transparent<Equal>;

    template<class, class, class, class, class> friend class multi_table; // To merge.
    template<class, class, class, class, class> friend class stable_table;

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
    using const_iterator = multi_iterator<const value_type, element>;
    using iterator = std::conditional_t<is_map, multi_iterator<value_type, element>, const_iterator>;
    using node_type = nodes::handle<lone, Key, Mapped, Allocator>;

    // ------------------------------------------------- construction

    multi_table() noexcept(std::is_nothrow_default_constructible_v<Hash> && std::is_nothrow_default_constructible_v<Equal> &&
                           std::is_nothrow_default_constructible_v<Allocator>)
        requires std::is_default_constructible_v<Hash> && std::is_default_constructible_v<Equal> && std::is_default_constructible_v<Allocator> = default;
    explicit multi_table(size_type buckets, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : hash_(hash), equal_(equal), alloc_(alloc) { if (buckets) rehash(buckets); }
    multi_table(size_type buckets, const Allocator& alloc) : multi_table(buckets, Hash(), Equal(), alloc) {}
    multi_table(size_type buckets, const Hash& hash, const Allocator& alloc) : multi_table(buckets, hash, Equal(), alloc) {}
    explicit multi_table(const Allocator& alloc) : multi_table(0, Hash(), Equal(), alloc) {}

    template<input_iterator I>
    multi_table(I first, I last, size_type buckets = 0, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : multi_table(buckets, hash, equal, alloc) { insert(first, last); }
    template<input_iterator I>
    multi_table(I first, I last, size_type buckets, const Allocator& alloc) : multi_table(first, last, buckets, Hash(), Equal(), alloc) {}
    template<input_iterator I>
    multi_table(I first, I last, size_type buckets, const Hash& hash, const Allocator& alloc) : multi_table(first, last, buckets, hash, Equal(), alloc) {}
    multi_table(std::initializer_list<value_type> values, size_type buckets = 0, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : multi_table(values.begin(), values.end(), buckets, hash, equal, alloc) {}
    multi_table(std::initializer_list<value_type> values, size_type buckets, const Allocator& alloc) : multi_table(values, buckets, Hash(), Equal(), alloc) {}
    multi_table(std::initializer_list<value_type> values, size_type buckets, const Hash& hash, const Allocator& alloc)
        : multi_table(values, buckets, hash, Equal(), alloc) {}
    template<input_iterator I>
    multi_table(I first, I last, const Allocator& alloc) : multi_table(first, last, 0, Hash(), Equal(), alloc) {}
    multi_table(std::initializer_list<value_type> values, const Allocator& alloc) : multi_table(values, 0, Hash(), Equal(), alloc) {}
#if VIBES_CPP23_RANGES
    template<elements_of<value_type> R>
    multi_table(std::from_range_t, R&& r, size_type buckets = 0, const Hash& hash = Hash(), const Equal& equal = Equal(), const Allocator& alloc = Allocator())
        : multi_table(buckets, hash, equal, alloc) { insert_range(std::forward<R>(r)); }
    template<elements_of<value_type> R>
    multi_table(std::from_range_t, R&& r, size_type buckets, const Allocator& alloc) : multi_table(std::from_range, std::forward<R>(r), buckets, Hash(), Equal(), alloc) {}
    template<elements_of<value_type> R>
    multi_table(std::from_range_t, R&& r, size_type buckets, const Hash& hash, const Allocator& alloc)
        : multi_table(std::from_range, std::forward<R>(r), buckets, hash, Equal(), alloc) {}
    template<elements_of<value_type> R>
    multi_table(std::from_range_t, R&& r, const Allocator& alloc) : multi_table(std::from_range, std::forward<R>(r), 0, Hash(), Equal(), alloc) {}
#endif

    multi_table(const multi_table& o)
        : multi_table(0, o.hash_, o.equal_, alloc_traits::select_on_container_copy_construction(o.alloc_)) { copy_elements(o); }
    multi_table(const multi_table& o, const std::type_identity_t<Allocator>& alloc) : multi_table(0, o.hash_, o.equal_, alloc) { copy_elements(o); }

    multi_table(multi_table&& o) noexcept(std::is_nothrow_copy_constructible_v<Hash> && std::is_nothrow_copy_constructible_v<Equal>)
        : hash_(o.hash_), equal_(o.equal_), alloc_(std::move(o.alloc_)) { steal(o); }
    multi_table(multi_table&& o, const std::type_identity_t<Allocator>& alloc)
        noexcept(alloc_traits::is_always_equal::value && std::is_nothrow_copy_constructible_v<Hash> && std::is_nothrow_copy_constructible_v<Equal>) : multi_table(0, o.hash_, o.equal_, alloc) {
        if (same_alloc(o)) steal(o);
        else move_elements(o);
    }

    ~multi_table() { destroy(); }

    multi_table& operator=(const multi_table& o) {
        if (this == std::addressof(o)) return *this;
        if constexpr (!busy() && std::is_nothrow_copy_assignable_v<Hash> && std::is_nothrow_copy_assignable_v<Equal>) {
            if (copy_into_places(o)) {
                hash_ = o.hash_;
                equal_ = o.equal_;
                return *this;
            }
        }
        if (restless()) clear();
        else destroy();
        if constexpr (alloc_traits::propagate_on_container_copy_assignment::value) alloc_ = o.alloc_;
        hash_ = o.hash_;
        equal_ = o.equal_;
        copy_elements(o);
        return *this;
    }
    multi_table& operator=(multi_table&& o) noexcept((alloc_traits::is_always_equal::value || alloc_traits::propagate_on_container_move_assignment::value) &&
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
        if (reset) return *this;
        if constexpr (new_alloc) {
            alloc_ = std::move(o.alloc_);
            steal(o);
        } else if (same_alloc(o)) steal(o);
        else move_elements(o);
        return *this;
    }
    multi_table& operator=(std::initializer_list<value_type> values) {
        clear();
        insert(values.begin(), values.end());
        return *this;
    }

    allocator_type get_allocator() const noexcept { return alloc_; }
    hasher hash_function() const { return hash_; }
    key_equal key_eq() const { return equal_; }

    // ---------------------------------------------------- iteration

    iterator begin() noexcept { return iterator(first()); }
    iterator end() noexcept { return iterator(); }
    const_iterator begin() const noexcept { return const_iterator(first()); }
    const_iterator end() const noexcept { return const_iterator(); }
    const_iterator cbegin() const noexcept { return begin(); }
    const_iterator cend() const noexcept { return end(); }

    [[nodiscard]] bool empty() const noexcept { return index_.size() == 0; }
    size_type size() const noexcept { return index_.size(); }
    size_type max_size() const noexcept {
        return std::min<size_type>(alloc_traits::max_size(alloc_), static_cast<size_type>(std::numeric_limits<difference_type>::max()) / (sizeof(element) + 2 * sizeof(void*)));
    }

    // ------------------------------------------------------- lookup

    iterator find(const Key& k) { return iterator(look(k)); }
    const_iterator find(const Key& k) const { return const_iterator(look(k)); }
    bool contains(const Key& k) const { return look(k); }
    size_type count(const Key& k) const { return run_length(look(k)); }
    std::pair<iterator, iterator> equal_range(const Key& k) { return run<iterator>(look(k)); }
    std::pair<const_iterator, const_iterator> equal_range(const Key& k) const { return run<const_iterator>(look(k)); }

    template<class Q> requires other_key<Q> iterator find(const Q& q) { return iterator(look(q)); }
    template<class Q> requires other_key<Q> const_iterator find(const Q& q) const { return const_iterator(look(q)); }
    template<class Q> requires other_key<Q> bool contains(const Q& q) const { return look(q); }
    template<class Q> requires other_key<Q> size_type count(const Q& q) const { return run_length(look(q)); }
    template<class Q> requires other_key<Q> std::pair<iterator, iterator> equal_range(const Q& q) { return run<iterator>(look(q)); }
    template<class Q> requires other_key<Q> std::pair<const_iterator, const_iterator> equal_range(const Q& q) const { return run<const_iterator>(look(q)); }

    // ---------------------------------------------------- insertion

    iterator insert(const value_type& v) { return emplace(v); }
    iterator insert(value_type&& v) { return emplace(std::move(v)); }
    template<class P> requires (is_map && std::is_constructible_v<value_type, P&&> && !std::is_same_v<std::remove_cvref_t<P>, value_type>)
    iterator insert(P&& p) { return emplace(std::forward<P>(p)); }
    iterator insert(const_iterator hint, const value_type& v) { return emplace_hint(hint, v); }
    iterator insert(const_iterator hint, value_type&& v) { return emplace_hint(hint, std::move(v)); }
    template<class P> requires (is_map && std::is_constructible_v<value_type, P&&> && !std::is_same_v<std::remove_cvref_t<P>, value_type>)
    iterator insert(const_iterator hint, P&& p) { return emplace_hint(hint, std::forward<P>(p)); }
    template<input_iterator I>
    void insert(I first, I last) {
        if constexpr (std::forward_iterator<I>) make_room_for(static_cast<size_type>(std::distance(first, last)));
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
    iterator emplace(Args&&... args) { return emplace_hint(end(), std::forward<Args>(args)...); }
    // After the hint if that has the same key. This is the way to choose the order of equal elements.
    template<class... Args>
    iterator emplace_hint(const_iterator hint, Args&&... args) {
        const making now(*this);
        pending made(*this, std::forward<Args>(args)...);
        const Key& k = types::key_of(made.at->value);
        const std::uint64_t h = needs_hash() ? hash_with(hash_, k) : 0;
        if (!has_room()) [[unlikely]] make_room();
        if (hint.at_ && same_key(hint.at_, k, h)) return iterator(link_after(hint.at_, made.release(), h));
        const found same = look_for(k, h);
        return iterator(link(made.release(), h, same));
    }

    // ------------------------------------------------------ removal

    iterator erase(const_iterator pos) noexcept {
        element* const next = pos.at_->after();
        unlink(pos.at_);
        destroy_element(pos.at_);
        return iterator(next);
    }
    iterator erase(iterator pos) noexcept requires is_map { return erase(const_iterator(pos)); }
    iterator erase(const_iterator first, const_iterator last) noexcept {
        while (first != last) first = erase(first);
        return iterator(first.at_);
    }
    size_type erase(const Key& k) { return erase_run(look_up(k)); }
#if __cplusplus > 202002L
    // Not for what converts to an iterator, which means the element there.
    template<class Q> requires (other_key<Q> && !std::convertible_to<Q, iterator> && !std::convertible_to<Q, const_iterator>)
    size_type erase(Q&& q) { return erase_run(look_up(q)); }
#endif

    // Destructors must not use the container here, as with std.
    void clear() noexcept {
        if (restless()) [[unlikely]] return clear_restless();
        destroy_elements();
        index_.forget_all();
    }

    // Allocators don't throw when they are swapped, and unequal ones that stay behind are not allowed.
    void swap(multi_table& o) noexcept(std::is_nothrow_swappable_v<Hash> && std::is_nothrow_swappable_v<Equal>) {
        using std::swap;
        if constexpr (alloc_traits::propagate_on_container_swap::value) swap(alloc_, o.alloc_);
        swap(hash_, o.hash_);
        swap(equal_, o.equal_);
        swap(first_, o.first_);
        swap(last_, o.last_);
        swap(index_, o.index_);
        swap(pool_, o.pool_);
    }
    friend void swap(multi_table& a, multi_table& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }

    // ------------------------------------------------- node handles

    // See stable_table and nodes.hpp.
    node_type extract(const_iterator pos) {
        want();
        if (!pool_.alone()) nodes::refuse();
        node_type node = lone::template make<node_type>(std::addressof(pos.at_->value), alloc_);
        unlink(pos.at_);
        return node;
    }
    node_type extract(iterator pos) requires is_map { return extract(const_iterator(pos)); }
    node_type extract(const Key& k) { return extract_found(look(k)); }
#if __cplusplus > 202002L
    template<class Q> requires (other_key<Q> && !std::convertible_to<Q, iterator> && !std::convertible_to<Q, const_iterator>)
    node_type extract(Q&& q) { return extract_found(look(q)); }
#endif
    iterator insert(node_type&& node) { return insert_kept(node, nullptr); }
    iterator insert(const_iterator hint, node_type&& node) { return insert_kept(node, hint.at_); }

    template<class H, class E>
    void merge(multi_table<Key, Mapped, H, E, Allocator>& o) {
        if constexpr (std::is_same_v<multi_table<Key, Mapped, H, E, Allocator>, multi_table>) if (this == std::addressof(o)) return;
        take_all(o);
    }
    template<class H, class E>
    void merge(multi_table<Key, Mapped, H, E, Allocator>&& o) { merge(o); }
    template<class H, class E>
    void merge(stable_table<Key, Mapped, H, E, Allocator>& o) { take_all(o); }
    template<class H, class E>
    void merge(stable_table<Key, Mapped, H, E, Allocator>&& o) { take_all(o); }

    friend bool operator==(const multi_table& a, const multi_table& b) { return a.equals(b); }

    // ------------------------------------------------------ buckets

private:
    // As in stable_table, but f(first, hash) gets the first element of each key.
    bucket_shape shape_now() const noexcept { return index_.shape(std::max<size_type>(most_unplaced, 1)); }
    template<class H> // Hash, or no_hash if the elements know theirs.
    static std::uint64_t hash_by(const H& hash, const element* e) noexcept(saves_hash || std::is_nothrow_invocable_v<const Hash&, const Key&>) {
        if constexpr (saves_hash) return e->hash;
        else return hash_with(hash, types::key_of(e->value));
    }
    template<class H, class F>
    static void each_in_bucket(const index& t, const H& hash, const bucket_shape& s, size_type bucket, F f) {
        t.each_near(s, bucket, [&](size_type place) {
            element* const e = *t.cell(place);
            std::uint64_t h;
            if constexpr (keeps_keys && !saves_hash) h = hash_with(hash, t.key(place));
            else h = hash_by(hash, e);
            if (index::bucket(s, h) == bucket) f(e, h);
        });
    }

public:
    // Goes through the keys of a bucket in the order of their hashes. Keys with the same hash come in the order
    // of the list, which an insertion or a rebuild never changes, and so does everything without a table.
    class const_local_iterator : follower {
    public:
        using iterator_category = std::forward_iterator_tag;
        using value_type = value;
        using difference_type = std::ptrdiff_t;
        using pointer = const value*;
        using reference = const value&;

        const_local_iterator() = default;
        reference operator*() const noexcept { return at_->value; }
        pointer operator->() const noexcept { return std::addressof(at_->value); }
        const_local_iterator& operator++() { advance(); return *this; }
        const_local_iterator operator++(int) { const_local_iterator old = *this; advance(); return old; }
        friend bool operator==(const const_local_iterator& a, const const_local_iterator& b) noexcept { return a.at_ == b.at_; }

    protected:
        friend class multi_table;
        const_local_iterator(const multi_table& t, size_type bucket) : hash_(t.hash_), shape_(t.shape_now()), bucket_(bucket) {
            if (t.empty()) return;
            if (!t.index_.allocated()) at_ = in_bucket(t.first());
            else if (step(t.index_)) this->follow(t.index_);
        }
        void advance() {
            element* const next = at_->after();
            if (next && !next->leads()) at_ = next;
            else if (this->following()) {
                if (!step(this->template table<index>())) this->leave();
            } else at_ = shape_.groups ? in_bucket(next) : nullptr;
        }
        std::uint64_t hash_of(const element* e) const { return hash_by(hash_.hash(), e); }
        // The first key from e on, which is the first with its key.
        element* in_bucket(element* e) const {
            for (; e; e = e->after()) if (e->leads() && index::bucket(shape_, hash_of(e)) == bucket_) break;
            return e;
        }
        element* with_hash(element* e, std::uint64_t h) const {
            for (; e; e = e->after()) if (e->leads() && hash_of(e) == h) break;
            return e;
        }
        // Goes to the next key. Returns whether there is another one after that.
        bool step(const index& t) {
            const std::uint64_t here = at_ ? hash_of(at_) : 0;
            const auto hashes = hash_.hash();
            element* next = nullptr;
            std::uint64_t least = 0;
            size_type same = 0, like_next = 0, after = 0; // How many keys have the hash of this one, that of next, and higher ones.
            each_in_bucket(t, hashes, shape_, bucket_, [&](element* e, std::uint64_t h) {
                if (at_ && h <= here) {
                    same += h == here;
                    return;
                }
                if (next && h > least) return void(++after);
                if (!next || h < least) {
                    after += like_next;
                    like_next = 0;
                    least = h;
                    next = e;
                }
                ++like_next;
            });
            if (same > 1) [[unlikely]] if (element* const e = with_hash(at_->after(), here)) return at_ = e, true;
            if (like_next > 1) [[unlikely]] {
                while (element* const e = next->before()) next = e;
                next = with_hash(next, least);
            }
            at_ = next;
            if (like_next + after > 1) return true;
            shape_.groups = 0; // The next step ends.
            return false;
        }

        element* at_ = nullptr;
        [[no_unique_address]] std::conditional_t<saves_hash, no_hash, hash_copy<Hash>> hash_;
        bucket_shape shape_;
        size_type bucket_ = 0;
    };
    class mutable_local_iterator : public const_local_iterator {
        using base = const_local_iterator;
        using base::base;
        friend class multi_table;
    public:
        using pointer = value*;
        using reference = value&;
        mutable_local_iterator() = default;
        reference operator*() const noexcept { return this->at_->value; }
        pointer operator->() const noexcept { return std::addressof(this->at_->value); }
        mutable_local_iterator& operator++() { this->advance(); return *this; }
        mutable_local_iterator operator++(int) { mutable_local_iterator old = *this; this->advance(); return old; }
    };
    using local_iterator = std::conditional_t<is_map, mutable_local_iterator, const_local_iterator>;

    size_type bucket_count() const noexcept { return shape_now().buckets; }
    size_type max_bucket_count() const noexcept { return max_size(); }
    size_type bucket(const Key& k) const { return index::bucket(shape_now(), hash_with(hash_, k)); }
    size_type bucket_size(size_type n) const {
        size_type count = 0;
        const auto add = [&](element* e, std::uint64_t) { count += run_length(e); };
        if (index_.allocated()) each_in_bucket(index_, hash_, shape_now(), n, add);
        else for (element* e = first(); e; e = e->after()) count += index::bucket(shape_now(), hash_of(e)) == n;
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
    void reserve(size_type n) {
        if (n > max_size()) ::vibes::detail::fail<std::length_error>("vibes: too many elements");
        if (!index_.allocated() && n <= most_unplaced) return;
        if (n > index_.limit()) rebuild(std::max(index::cells_for(n), index_.cells()));
    }

private:
    // Asked only inside functions, where the types are complete.
    template<class E = element> static constexpr bool busy() { return E::busy; } // Clang 22 rejects a variable template here.

    // While one exists, code of the user's may run that uses the container, and clear() keeps all memory.
    struct making {
        multi_table& table;
        const unsigned before;
        explicit making(multi_table& t) noexcept : table(t), before(busy() ? t.index_.state() : 0) { if constexpr (busy()) t.index_.set_state(1); }
        making(const making&) = delete;
        ~making() { if constexpr (busy()) table.index_.set_state(before); }
    };
    bool restless() const noexcept {
        if constexpr (busy()) return index_.state() != 0;
        else return false;
    }

    // A place that is not an element's yet.
    struct vacancy {
        multi_table& table;
        element* at;

        explicit vacancy(multi_table& t) : table(t), at(t.pool_.take(t.alloc_, [&] { return t.next_block(); })) {}
        vacancy(multi_table& t, size_type more) : table(t), at(t.pool_.take(t.alloc_, [&] { return more; })) {}
        ~vacancy() { if (at) table.pool_.give(table.alloc_, at); }
        vacancy(const vacancy&) = delete;
        element* release() noexcept { return std::exchange(at, nullptr); }
    };
    // A constructed element that is not in the table yet.
    struct pending : vacancy {
        template<class... Args>
        explicit pending(multi_table& t, Args&&... args) : vacancy(t) {
            alloc_traits::construct(t.alloc_, std::addressof(this->at->value), std::forward<Args>(args)...);
        }
        ~pending() { if (this->at) alloc_traits::destroy(this->table.alloc_, std::addressof(this->at->value)); }
    };

    // How many elements to make room for next. As many as there are, unless reserve() has announced more.
    size_type next_block() const noexcept {
        const size_type n = size(), limit = index_.limit();
        if (limit > 2 * n + index::width) return limit - n;
        return n < 8 ? std::max<size_type>(2 * n, 4) : n;
    }

    std::uint64_t hash_of(const element* e) const noexcept(saves_hash || std::is_nothrow_invocable_v<const Hash&, const Key&>) {
        return hash_by(hash_, e);
    }

    // The first element with some key, and where the table has it, if there is one.
    struct found {
        element* e = nullptr;
        element** cell = nullptr;
        std::size_t place = npos;
    };
    // Without a table, the keys say it all if both functions are the standard's.
    static constexpr bool by_key = only_keys || keeps_keys;
    bool needs_hash() const noexcept { return saves_hash || !by_key || index_.allocated() || !has_room(); }
    // The first element that is the same is also the first with its key.
    template<class Same>
    element* look_through(Same same) const {
        for (element* e = first(); e; e = e->after())
            if (same(e)) return e;
        return nullptr;
    }
    template<class Q>
    element* look_through_keys(const Q& q) const {
        return look_through([&](const element* e) { return static_cast<bool>(equal_(types::key_of(e->value), q)); });
    }
    // Just the element. Always inlined, so that the few elements without a table are compared where the caller is.
    template<class Q>
    [[gnu::always_inline]] element* look(const Q& q) const {
#if defined(__clang__)
        if (!index_.allocated()) [[likely]] { // A few elements notice an extra jump, a table doesn't. GCC would spill more.
#else
        if (!index_.allocated()) {
#endif
            if constexpr (by_key) return look_through_keys(q);
            else if (empty()) return nullptr;
            else {
                const std::uint64_t h = hash_with(hash_, q);
                if constexpr (saves_hash) return look_through(same_as(q, h));
                else return look_through([&](const element* e) { return hash_of(e) == h && equal_(types::key_of(e->value), q); });
            }
        }
        return look_in_table(q);
    }
    template<class Q>
    element* look_in_table(const Q& q) const {
        if constexpr (keeps_keys) if (index_.groups() == 1) return element_in(index_.seek_lone(q));
        const std::uint64_t h = hash_with(hash_, q);
        return element_in(index_.seek(h, q, same_as(q, h)));
    }
    static element* element_in(element* const* cell) noexcept {
        if (!cell) return nullptr;
        element* const e = *cell;
#if defined(__GNUC__) || defined(__clang__)
        if (!e) __builtin_unreachable(); // Whether the key is here is known without loading this.
#endif
        return e;
    }
    template<class Q>
    [[gnu::always_inline]] auto same_as(const Q& q, std::uint64_t h) const {
        return [this, &q, h](const element* e) {
            if constexpr (!saves_hash || only_keys) static_cast<void>(h);
            else if (e->hash != h) return false;
            return static_cast<bool>(equal_(types::key_of(e->value), q));
        };
    }
    // Also where the table has it, to erase it.
    template<class Q>
    found look_up(const Q& q) const {
        if (!index_.allocated()) return {look(q)};
        const std::uint64_t h = hash_with(hash_, q);
        const std::size_t pos = index_.find(h, q, same_as(q, h));
        if (pos == npos) return {};
        element** const c = index_.cell(pos);
        return {*c, c, pos};
    }
    template<class Q>
    found look_for(const Q& q, std::uint64_t h) const {
        if (!index_.allocated()) {
            if constexpr (by_key) return {look_through_keys(q)};
            else return {look_through([&](const element* e) { return hash_of(e) == h && equal_(types::key_of(e->value), q); })};
        }
        if constexpr (keeps_keys) {
            element** const c = index_.seek_apart(h, q);
            return c ? found{*c, c} : found{};
        } else {
            const std::size_t pos = index_.find(h, q, same_as(q, h));
            if (pos == npos) return {};
            element** const c = index_.cell(pos);
            return {*c, c, pos};
        }
    }
    bool same_key(const element* e, const Key& k, std::uint64_t h) const {
        if constexpr (saves_hash) if (e->hash != h) return false;
        return static_cast<bool>(equal_(types::key_of(e->value), k)) && (by_key || saves_hash || hash_of(e) == h);
    }
    static size_type run_length(const element* e) noexcept {
        size_type n = 0;
        if (e) do { ++n; e = e->after(); } while (e && !e->leads());
        return n;
    }
    template<class I>
    static std::pair<I, I> run(element* e) noexcept { return {I(e), I(e ? e->after_equal() : nullptr)}; }

    bool has_room() const noexcept { return size() < (index_.allocated() ? index_.limit() : most_unplaced); }
    [[gnu::noinline]] void make_room() {
        // The allocator may add elements.
        do rebuild(index_.allocated() ? index_.cells_for_one_more() : std::max(index::cells_for(size() + 1), index::width));
        while (!has_room());
    }
    // For n more. If a table is almost full and erasures have lowered its limit, reserve() would rebuild it with the
    // same size, and again after a few more erasures. So this grows it as insertions one by one do.
    void make_room_for(size_type n) {
        const size_type all = size() + n;
        if (index_.allocated() && all > index_.limit() && all <= max_size()) rebuild(std::max(index::cells_for(all), index_.cells_for_one_more()));
        else reserve(all);
    }
    // Nothing can fail from here on.
    element* link(element* e, std::uint64_t h, const found& same) noexcept {
        if constexpr (saves_hash) e->hash = h;
        if (same.e) {
            element* const before = same.e->before();
            e->next = same.e;
            e->set_before(before, true);
            same.e->set_before(e, false);
            next_of(before) = e;
            if (same.cell) *same.cell = e;
            index_.count_one();
        } else {
            append(e, true);
            if (index_.allocated()) index_.place(h, types::key_of(e->value), e);
            else index_.count_one();
        }
        return e;
    }
    element* link_after(element* same, element* e, std::uint64_t h) noexcept {
        if constexpr (saves_hash) e->hash = h;
        element* const next = same->after();
        e->next = next;
        e->set_before(same, false);
        if (next) next->set_before(e, next->leads());
        else last_ = e;
        same->next = e;
        index_.count_one();
        return e;
    }
    element* first() const noexcept { return static_cast<element*>(first_); }
    in_list*& next_of(element* e) noexcept { return e ? e->next : first_; }
    void append(element* e, bool leads) noexcept {
        e->next = nullptr;
        e->set_before(last_, leads);
        next_of(last_) = e;
        last_ = e;
    }
    std::size_t position(const element* e) const noexcept {
        const std::uint64_t h = hash_of(e);
        // Often after an erasure, which has just written the marks.
        if constexpr (keeps_keys) return index_.find_apart(h, types::key_of(e->value));
        else return index_.find(h, types::key_of(e->value), [e](const element* c) { return c == e; });
    }
    // Take an element out, but leave it as it is.
    void unlink(element* e) noexcept {
        element *const next = e->after(), *const before = e->before();
        const bool more = next && !next->leads(), leads = e->leads();
        if (leads && index_.allocated()) {
            const std::size_t pos = position(e);
            if (more) {
                *index_.cell(pos) = next;
                index_.uncount_one();
            } else index_.remove(pos);
        } else index_.uncount_one();
        if (next) next->set_before(before, leads || !more);
        else last_ = before;
        next_of(before) = next;
    }
    void destroy_element(element* e) noexcept {
        const making now(*this);
        alloc_traits::destroy(alloc_, std::addressof(e->value));
        pool_.give(alloc_, e);
    }
    size_type erase_run(const found& at) noexcept {
        if (!at.e) return 0;
        element *const before = at.e->before(), *last = at.e;
        size_type n = 1;
        for (element* e = last->after(); e && !e->leads(); e = e->after(), ++n) last = e;
        element* const next = last->after();
        const size_type left = size() - n;
        if (at.cell) index_.remove(at.place);
        index_.count_as(left);
        if (next) next->set_before(before, true);
        else last_ = before;
        next_of(before) = next;
        last->next = nullptr;
        for (element* e = at.e; e;) destroy_element(std::exchange(e, e->after()));
        return n;
    }
    [[gnu::noinline, gnu::cold]] void clear_restless() noexcept {
        while (!empty()) erase(begin());
    }

    node_type extract_found(element* e) { return e ? extract(const_iterator(e)) : node_type(); }
    iterator insert_kept(node_type& node, element* hint) {
        want();
        return node ? adopt(lone::look(node), hint, [&] { lone::forget(node); }) : end();
    }
    // Add an element that has memory of its own. Calls leave() once nothing can fail any more.
    template<class Leave>
    iterator adopt(value_type* v, element* hint, Leave leave) {
        if (!pool_.alone()) {
            if (!empty() || restless()) nodes::refuse();
            pool_.release(alloc_);
            pool_.be_alone(nodes_kind::code());
        }
        const Key& k = types::key_of(*v);
        const std::uint64_t h = hash_with(hash_, k);
        if (!has_room()) make_room();
        if (hint && !same_key(hint, k, h)) hint = nullptr;
        const found same = hint ? found() : look_for(k, h);
        leave();
        element* const e = element::of(v); // Not made with new, or GCC drops what was just written to the value.
        return iterator(hint ? link_after(hint, e, h) : link(e, h, same));
    }
    template<class Table>
    void take_all(Table& o) {
        want();
        o.want();
        if (o.empty()) return;
        if (!o.has_lone_elements()) nodes::refuse();
        for (auto it = o.cbegin(); it != o.cend();) {
            const auto at = it++;
            adopt(const_cast<value_type*>(std::addressof(*at)), nullptr, [&] { o.let_go(at); });
        }
    }
    static void want() noexcept { nodes::want<nodes_kind>(); }
    bool has_lone_elements() const noexcept { return pool_.alone(); }
    void let_go(const_iterator at) noexcept { unlink(at.at_); }

    bool equals(const multi_table& o) const {
        if (size() != o.size()) return false;
        // Side by side as long as the order is the same, which is common, for example after a copy.
        const element *from = first(), *a = from;
        for (const element* b = o.first(); a; a = a->after(), b = b->after()) {
            if (a->leads() != b->leads()) break;
            if (a->leads()) from = a;
            if (!(a->value == b->value)) break;
        }
        if (!a) return true;
        // All keys in front of from are done.
        for (const element* e = from; e;) {
            const element* same = o.look(types::key_of(e->value));
            if (!same) return false;
            const element* const leader = e;
            const element* const other = same;
            for (bool more = true; more;) {
                if constexpr (is_map || !only_keys) if (!(e->value == same->value)) {
                    if (!same_in_any_order(leader, other)) return false;
                    e = leader->after_equal();
                    break;
                }
                e = e->after();
                same = same->after();
                more = e && !e->leads();
                if (more != (same && !same->leads())) return false;
            }
        }
        return true;
    }
    [[gnu::noinline]] static bool same_in_any_order(const element* a, const element* b) {
        if (run_length(a) != run_length(b)) return false;
        const auto at = [](const element* x) { return const_iterator(const_cast<element*>(x)); };
        return std::is_permutation(at(b), at(b->after_equal()), at(a));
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
        // With many equal elements the old table is quicker to walk than the list. Otherwise the list is, for a
        // small table, because the old one fills the same new group again and again.
        const bool many_equal = index_.allocated() && 2 * index_.taken() < size();
        if (fresh.table.groups() <= index::newcomers::most && !many_equal) {
            typename index::newcomers in(fresh.table);
            for (element* e = first(); e; e = e->after()) if (e->leads()) in.place(hash_of(e), types::key_of(e->value), e);
        } else if (index_.allocated() && (keeps_keys || many_equal)) {
            index_.for_each([&](std::size_t pos) {
                element* const e = *index_.cell(pos);
                if constexpr (keeps_keys) fresh.table.place(hash_with(hash_, index_.key(pos)), index_.key(pos), e);
                else fresh.table.place(hash_of(e), types::key_of(e->value), e);
            });
        } else if constexpr (keeps_keys) { // Room for many, but only the few elements without a table.
            for (element* e = first(); e; e = e->after()) if (e->leads()) fresh.table.place(hash_of(e), types::key_of(e->value), e);
        } else each_hashed(fresh.table, [&](element* e, std::uint64_t h) { if (e->leads()) fresh.table.place(h, types::key_of(e->value), e); });
        fresh.table.count_as(size());
        std::swap(index_, fresh.table);
        follower::rebuilt(fresh.table, index_);
    }
    // f(element, hash) for all, in order. Starts loading the group in to for some elements at once, since those
    // are all over the table.
    template<class F>
    void each_hashed(const index& to, F f) const {
        constexpr std::size_t batch = 32;
        std::uint64_t hashes[batch];
        for (element *from = first(), *e; from; from = e) {
            std::size_t n = 0;
            for (e = from; e && n < batch; e = e->after(), ++n)
                if (e->leads()) to.prefetch_home(hashes[n] = hash_of(e));
                else hashes[n] = n ? hashes[n - 1] : hash_of(e);
            for (std::size_t i = 0; i < n; ++i) f(std::exchange(from, from->after()), hashes[i]);
        }
    }

    void copy_elements(const multi_table& o) {
        if constexpr (!busy()) if (copy_into_places(o)) return;
        take_elements(o, [](const value_type& v) -> const value_type& { return v; });
    }
    // Copies all elements into the places that are here and as many new ones as it takes. Strings keep their memory.
    // Returns false, and has done nothing, if this is no such case.
    [[gnu::noinline]] bool copy_into_places(const multi_table& o) {
        const size_type n = o.size();
        if (!n || nodes::wanted_code<nodes_kind>() || pool_.alone() || o.pool_.alone()) return false;
        if (pool_.places() > 2 * n + 8) return false; // Gives memory back. Insertions one by one take up to so many places.
        if (first_ && n > most_in_place()) return false; // Comes back when nothing is here.
        if (index::groups_of(index::cells_for(n)) > 4096) return false; // Larger than most second level caches: with prefetches.
        struct guard { // If something throws, the table is left without elements and memory.
            multi_table* t;
            element* gone = nullptr; // An element in the list whose value is destroyed.
            ~guard() { if (t) [[unlikely]] t->drop_all_but(gone); }
        } now{this};
        const size_type more = n - std::min(n, size()); // Than there are now.
        const size_type cells = index_.cells(); // 0 without memory.
        if (n <= index::limit_of(cells) && (index_.groups() == 1 || cells <= 2 * index::cells_for(n))) {
            if (index_.groups() > 1) index_.forget_all(); // One group is written as a whole.
        } else {
            index_.release(alloc_);
            if (n > index::width) index_.allocate(alloc_, index::cells_for(n));
            else if (n > most_unplaced) index_.allocate_unset(alloc_, index::cells_for(n));
        }
        // Side by side if nothing here is worth keeping.
        const bool fits = n <= pool_.most(), reset = fits && std::is_trivially_destructible_v<value_type>;
        if (reset) first_ = nullptr, last_ = nullptr;
        element *last, *old = nullptr;
        if (element* const at = first_ || !fits ? nullptr : pool_.template row<std::is_trivially_destructible_v<value_type>>(alloc_, n)) {
            first_ = side_by_side::known_to_work ? at : nullptr;
            last = each_copy(o, side_by_side{*this, at}).last;
        } else {
            const reusing done = each_copy(o, reusing{*this, more, now.gone, first()});
            last = done.last;
            old = done.old;
        }
        index_.count_as(n);
        now.t = nullptr;
        last->next = nullptr;
        last_ = last;
        while (old) {
            element* const e = std::exchange(old, old->after());
            alloc_traits::destroy(alloc_, std::addressof(e->value));
            pool_.give(alloc_, e);
        }
        return true;
    }
    // An assignment leaves elements where the old order put them. A loop over many of those waits for memory, so more
    // than this are laid out again. Without destructors that costs nothing more.
    static constexpr size_type most_in_place() noexcept {
        return std::is_trivially_destructible_v<value_type> ? decltype(pool_)::most() : 512 * 1024 / sizeof(element);
    }
    // Each copies one element after the other. They have no destructors and are passed by value, so that compilers
    // keep them in registers. The list has all elements that are there at any time, in case a copy throws.
    struct side_by_side {
        static constexpr bool known_to_work = std::is_nothrow_copy_constructible_v<value_type>;
        multi_table& t;
        element* at;
        element* last = nullptr;

        [[gnu::always_inline]] element* operator()(const element* from) {
            element* const e = ::new (static_cast<void*>(at)) element;
            alloc_traits::construct(t.alloc_, std::addressof(e->value), std::as_const(from->value));
            ++at;
            if constexpr (known_to_work) {
                e->next = at;
                e->set_before(last, from->leads());
            } else t.append(e, from->leads());
            if constexpr (saves_hash) e->hash = from->hash;
            return last = e;
        }
    };
    struct reusing { // The places of the elements that are here. They stay in the list until it is their turn.
        multi_table& t;
        size_type more; // Elements to come after those.
        element*& gone;
        element* old;
        element* last = nullptr;

        [[gnu::always_inline]] element* operator()(const element* from) {
            element* e = old;
            if (e) {
                old = e->after();
                if constexpr (keeps_memory<value_type>) e->value = from->value;
                else {
                    if constexpr (!side_by_side::known_to_work) gone = e;
                    alloc_traits::destroy(t.alloc_, std::addressof(e->value));
                    alloc_traits::construct(t.alloc_, std::addressof(e->value), std::as_const(from->value));
                    if constexpr (!side_by_side::known_to_work) gone = nullptr;
                }
                e->set_before(last, from->leads());
            } else e = add(from);
            if constexpr (saves_hash) e->hash = from->hash;
            return last = e;
        }
        element* add(const element* from) {
            vacancy made(t, more);
            alloc_traits::construct(t.alloc_, std::addressof(made.at->value), std::as_const(from->value));
            t.append(made.at, from->leads());
            --more;
            return made.release();
        }
    };
    // Copies all elements of o, in order, and enters them in the empty table.
    template<class Copy>
    [[gnu::always_inline]] Copy each_copy(const multi_table& o, Copy copy) {
        if (!index_.allocated()) for (const element* from = o.first(); from; from = from->after()) copy(from);
        else if (index_.groups() == 1) { // No cell overflows.
            typename index::lone_writer in(index_); // MSVC takes its name for protected, so only the variable is asked below.
            for (const element* from = o.first(); from; from = from->after()) {
                element* const e = copy(from);
                if (from->leads()) in.put(decltype(in)::needs_hash ? o.hash_of(from) : 0, types::key_of(e->value), e);
            }
            in.finish();
        } else if (index_.groups() <= index::newcomers::most) {
            typename index::newcomers in(index_);
            for (const element* from = o.first(); from; from = from->after()) {
                element* const e = copy(from);
                if (from->leads()) in.place(o.hash_of(from), types::key_of(e->value), e);
            }
        } else {
            for (const element* from = o.first(); from; from = from->after()) {
                element* const e = copy(from);
                if (from->leads()) index_.place(o.hash_of(from), types::key_of(e->value), e);
            }
        }
        return copy;
    }
    [[gnu::noinline, gnu::cold]] void drop_all_but(element* gone) noexcept {
        if (gone) next_of(gone->before()) = gone->next;
        destroy_rest();
    }
    void move_elements(multi_table& o) {
        take_elements(o, [](const value_type& v) -> value_type&& { return std::move(const_cast<value_type&>(v)); });
        o.clear();
    }
    // This is empty. The order stays the same.
    template<class Pass>
    void take_elements(const multi_table& o, Pass pass) {
        reserve(o.size());
        o.each_hashed(index_, [&](element* from, std::uint64_t h) {
            pending made(*this, pass(from->value));
            element* const e = made.release();
            if constexpr (saves_hash) e->hash = h;
            append(e, from->leads());
            if (from->leads() && index_.allocated()) index_.place(h, types::key_of(e->value), e);
            else index_.count_one();
        });
    }

    bool same_alloc(const multi_table& o) const noexcept {
        if constexpr (alloc_traits::is_always_equal::value) return true;
        else return alloc_ == o.alloc_;
    }
    void steal(multi_table& o) noexcept {
        first_ = std::exchange(o.first_, nullptr);
        last_ = std::exchange(o.last_, nullptr);
        index_.steal(o.index_);
        pool_ = std::exchange(o.pool_, {});
    }
    void destroy_elements() noexcept {
        constexpr bool by_allocator = requires(Allocator& a, value_type* v) { a.destroy(v); };
        if (pool_.alone()) [[unlikely]] destroy_alone();
        else if constexpr (!std::is_trivially_destructible_v<value_type> || by_allocator)
            for (element* e = first(); e; e = e->after()) alloc_traits::destroy(alloc_, std::addressof(e->value));
        first_ = nullptr;
        last_ = nullptr;
        pool_.release(alloc_);
    }
    [[gnu::noinline, gnu::cold]] void destroy_alone() noexcept {
        for (element* e = first(); e;) {
            element* const gone = std::exchange(e, e->after());
            alloc_traits::destroy(alloc_, std::addressof(gone->value));
            pool_.drop(alloc_, gone);
        }
    }
    // Inlined for containers without memory, as after a move.
    [[gnu::always_inline]] void destroy() noexcept { if (!pool_.untouched() || index_.allocated()) destroy_rest(); }
    [[gnu::noinline]] void destroy_rest() noexcept {
        destroy_elements();
        index_.release(alloc_);
    }

    in_list* first_ = nullptr;
    element* last_ = nullptr;
    index index_;
    multi_pool<element, lone, nodes_kind> pool_;
    // Values even for types whose default constructor does nothing, such as pointers to functions.
    [[no_unique_address]] Hash hash_ = Hash();
    [[no_unique_address]] Equal equal_ = Equal();
    [[no_unique_address]] Allocator alloc_ = Allocator();
};

} // namespace detail::hashing

// std::unordered_multiset and std::unordered_multimap as of C++23. What unordered.hpp says about
// the other two holds for these as well. Equal elements are in the order that libstdc++ has: the
// newest one first. Iteration follows the order in which the keys came.
template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>, class Allocator = std::allocator<Key>>
class unordered_multiset : public detail::hashing::multi_table<Key, void, Hash, Equal, Allocator> {
    using core = detail::hashing::multi_table<Key, void, Hash, Equal, Allocator>;

public:
    using core::core;
    unordered_multiset() = default;
    unordered_multiset(std::initializer_list<typename core::value_type> values) : core(values) {} // GCC 12 deduces nothing from a list without it.
    unordered_multiset(const unordered_multiset&) = default;
    unordered_multiset(unordered_multiset&&) = default;
    unordered_multiset(const unordered_multiset& o, const std::type_identity_t<Allocator>& alloc) : core(o, alloc) {}
    unordered_multiset(unordered_multiset&& o, const std::type_identity_t<Allocator>& alloc) noexcept(std::is_nothrow_constructible_v<core, core, const Allocator&>) : core(std::move(o), alloc) {}
    unordered_multiset& operator=(const unordered_multiset&) = default;
    unordered_multiset& operator=(unordered_multiset&&) = default;
    unordered_multiset& operator=(std::initializer_list<typename core::value_type> values) {
        core::operator=(values);
        return *this;
    }

    void swap(unordered_multiset& o) noexcept(noexcept(std::declval<core&>().swap(o))) { core::swap(o); }
    friend void swap(unordered_multiset& a, unordered_multiset& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<detail::guides::iterator I, detail::guides::hash H = std::hash<detail::guides::element_t<I>>, detail::guides::not_allocator E = std::equal_to<detail::guides::element_t<I>>, detail::guides::allocator A = std::allocator<detail::guides::element_t<I>>>
unordered_multiset(I, I, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_multiset<detail::guides::element_t<I>, H, E, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
unordered_multiset(I, I, std::size_t, A) -> unordered_multiset<detail::guides::element_t<I>, std::hash<detail::guides::element_t<I>>, std::equal_to<detail::guides::element_t<I>>, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
unordered_multiset(I, I, A) -> unordered_multiset<detail::guides::element_t<I>, std::hash<detail::guides::element_t<I>>, std::equal_to<detail::guides::element_t<I>>, A>;
template<detail::guides::iterator I, detail::guides::hash H, detail::guides::allocator A>
unordered_multiset(I, I, std::size_t, H, A) -> unordered_multiset<detail::guides::element_t<I>, H, std::equal_to<detail::guides::element_t<I>>, A>;
template<class K, detail::guides::hash H = std::hash<K>, detail::guides::not_allocator E = std::equal_to<K>, detail::guides::allocator A = std::allocator<K>>
unordered_multiset(std::initializer_list<K>, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_multiset<K, H, E, A>;
template<class K, detail::guides::allocator A>
unordered_multiset(std::initializer_list<K>, std::size_t, A) -> unordered_multiset<K, std::hash<K>, std::equal_to<K>, A>;
template<class K, detail::guides::allocator A>
unordered_multiset(std::initializer_list<K>, A) -> unordered_multiset<K, std::hash<K>, std::equal_to<K>, A>;
template<class K, detail::guides::hash H, detail::guides::allocator A>
unordered_multiset(std::initializer_list<K>, std::size_t, H, A) -> unordered_multiset<K, H, std::equal_to<K>, A>;
#if VIBES_CPP23_RANGES
template<std::ranges::input_range R, detail::guides::hash H = std::hash<std::ranges::range_value_t<R>>, detail::guides::not_allocator E = std::equal_to<std::ranges::range_value_t<R>>, detail::guides::allocator A = std::allocator<std::ranges::range_value_t<R>>>
unordered_multiset(std::from_range_t, R&&, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_multiset<std::ranges::range_value_t<R>, H, E, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
unordered_multiset(std::from_range_t, R&&, std::size_t, A) -> unordered_multiset<std::ranges::range_value_t<R>, std::hash<std::ranges::range_value_t<R>>, std::equal_to<std::ranges::range_value_t<R>>, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
unordered_multiset(std::from_range_t, R&&, A) -> unordered_multiset<std::ranges::range_value_t<R>, std::hash<std::ranges::range_value_t<R>>, std::equal_to<std::ranges::range_value_t<R>>, A>;
template<std::ranges::input_range R, detail::guides::hash H, detail::guides::allocator A>
unordered_multiset(std::from_range_t, R&&, std::size_t, H, A) -> unordered_multiset<std::ranges::range_value_t<R>, H, std::equal_to<std::ranges::range_value_t<R>>, A>;
#endif

template<class Key, class Mapped, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>, class Allocator = std::allocator<std::pair<const Key, Mapped>>>
class unordered_multimap : public detail::hashing::multi_table<Key, Mapped, Hash, Equal, Allocator> {
    using core = detail::hashing::multi_table<Key, Mapped, Hash, Equal, Allocator>;

public:
    using core::core;
    unordered_multimap() = default;
    unordered_multimap(std::initializer_list<typename core::value_type> values) : core(values) {} // GCC 12 deduces nothing from a list without it.
    unordered_multimap(const unordered_multimap&) = default;
    unordered_multimap(unordered_multimap&&) = default;
    unordered_multimap(const unordered_multimap& o, const std::type_identity_t<Allocator>& alloc) : core(o, alloc) {}
    unordered_multimap(unordered_multimap&& o, const std::type_identity_t<Allocator>& alloc) noexcept(std::is_nothrow_constructible_v<core, core, const Allocator&>) : core(std::move(o), alloc) {}
    unordered_multimap& operator=(const unordered_multimap&) = default;
    unordered_multimap& operator=(unordered_multimap&&) = default;
    unordered_multimap& operator=(std::initializer_list<typename core::value_type> values) {
        core::operator=(values);
        return *this;
    }

    void swap(unordered_multimap& o) noexcept(noexcept(std::declval<core&>().swap(o))) { core::swap(o); }
    friend void swap(unordered_multimap& a, unordered_multimap& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<detail::guides::iterator I, detail::guides::hash H = std::hash<detail::guides::key_of<I>>, detail::guides::not_allocator E = std::equal_to<detail::guides::key_of<I>>, detail::guides::allocator A = std::allocator<detail::guides::pair_of<I>>>
unordered_multimap(I, I, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_multimap<detail::guides::key_of<I>, detail::guides::mapped_of<I>, H, E, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
unordered_multimap(I, I, std::size_t, A) -> unordered_multimap<detail::guides::key_of<I>, detail::guides::mapped_of<I>, std::hash<detail::guides::key_of<I>>, std::equal_to<detail::guides::key_of<I>>, A>;
template<detail::guides::iterator I, detail::guides::allocator A>
unordered_multimap(I, I, A) -> unordered_multimap<detail::guides::key_of<I>, detail::guides::mapped_of<I>, std::hash<detail::guides::key_of<I>>, std::equal_to<detail::guides::key_of<I>>, A>;
template<detail::guides::iterator I, detail::guides::hash H, detail::guides::allocator A>
unordered_multimap(I, I, std::size_t, H, A) -> unordered_multimap<detail::guides::key_of<I>, detail::guides::mapped_of<I>, H, std::equal_to<detail::guides::key_of<I>>, A>;
template<class K, class T, detail::guides::hash H = std::hash<std::remove_const_t<K>>, detail::guides::not_allocator E = std::equal_to<std::remove_const_t<K>>, detail::guides::allocator A = std::allocator<std::pair<const K, T>>>
unordered_multimap(std::initializer_list<std::pair<K, T>>, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_multimap<std::remove_const_t<K>, T, H, E, A>;
template<class K, class T, detail::guides::allocator A>
unordered_multimap(std::initializer_list<std::pair<K, T>>, std::size_t, A) -> unordered_multimap<std::remove_const_t<K>, T, std::hash<std::remove_const_t<K>>, std::equal_to<std::remove_const_t<K>>, A>;
template<class K, class T, detail::guides::allocator A>
unordered_multimap(std::initializer_list<std::pair<K, T>>, A) -> unordered_multimap<std::remove_const_t<K>, T, std::hash<std::remove_const_t<K>>, std::equal_to<std::remove_const_t<K>>, A>;
template<class K, class T, detail::guides::hash H, detail::guides::allocator A>
unordered_multimap(std::initializer_list<std::pair<K, T>>, std::size_t, H, A) -> unordered_multimap<std::remove_const_t<K>, T, H, std::equal_to<std::remove_const_t<K>>, A>;
#if VIBES_CPP23_RANGES
template<std::ranges::input_range R, detail::guides::hash H = std::hash<detail::guides::range_key<R>>, detail::guides::not_allocator E = std::equal_to<detail::guides::range_key<R>>, detail::guides::allocator A = std::allocator<detail::guides::range_pair<R>>>
unordered_multimap(std::from_range_t, R&&, std::size_t = 0, H = H(), E = E(), A = A()) -> unordered_multimap<detail::guides::range_key<R>, detail::guides::range_mapped<R>, H, E, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
unordered_multimap(std::from_range_t, R&&, std::size_t, A) -> unordered_multimap<detail::guides::range_key<R>, detail::guides::range_mapped<R>, std::hash<detail::guides::range_key<R>>, std::equal_to<detail::guides::range_key<R>>, A>;
template<std::ranges::input_range R, detail::guides::allocator A>
unordered_multimap(std::from_range_t, R&&, A) -> unordered_multimap<detail::guides::range_key<R>, detail::guides::range_mapped<R>, std::hash<detail::guides::range_key<R>>, std::equal_to<detail::guides::range_key<R>>, A>;
template<std::ranges::input_range R, detail::guides::hash H, detail::guides::allocator A>
unordered_multimap(std::from_range_t, R&&, std::size_t, H, A) -> unordered_multimap<detail::guides::range_key<R>, detail::guides::range_mapped<R>, H, std::equal_to<detail::guides::range_key<R>>, A>;
#endif

template<class K, class H, class E, class A, class P>
std::size_t erase_if(unordered_multiset<K, H, E, A>& s, P pred) { return detail::hashing::erase_where(s, pred); }
template<class K, class T, class H, class E, class A, class P>
std::size_t erase_if(unordered_multimap<K, T, H, E, A>& m, P pred) { return detail::hashing::erase_where(m, pred); }

namespace pmr {
template<class Key, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using unordered_multiset = vibes::unordered_multiset<Key, Hash, Equal, std::pmr::polymorphic_allocator<Key>>;
template<class Key, class Mapped, class Hash = std::hash<Key>, class Equal = std::equal_to<Key>>
using unordered_multimap = vibes::unordered_multimap<Key, Mapped, Hash, Equal, std::pmr::polymorphic_allocator<std::pair<const Key, Mapped>>>;
} // namespace pmr

} // namespace vibes
