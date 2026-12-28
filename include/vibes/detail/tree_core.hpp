#pragma once

#include "order_bits.hpp"
#include "rest_tree.hpp"

// No distribution: every key is in the tree. For pieces of dist::split that have no pattern.
namespace vibes::detail {

template<class Key, class Mapped, class Compare, class Allocator>
class tree_core {
public:
    using code = order_bits<Key, Compare>;
    using bits = typename code::bits;
    static constexpr bool is_map = !std::is_same_v<Mapped, bminus::none>;

private:
    using rest = rest_tree<bits, Mapped, Allocator>;
    rest rest_;
    [[no_unique_address]] Allocator alloc_;

    static spot of(typename rest::place p) { return p ? spot{0, p.pos, p.leaf} : spot{}; }
    static typename rest::place in(const spot& s) { return {s.leaf, s.pos}; }

public:
    tree_core() = default;
    explicit tree_core(const Allocator& alloc) : rest_(alloc), alloc_(alloc) {}
    tree_core(const tree_core&) = delete;

    const Allocator& allocator() const noexcept { return alloc_; }
    std::size_t size() const noexcept { return rest_.size(); }
    std::size_t outside() const noexcept { return 0; } // They are where they should be.
    std::size_t buckets() const noexcept { return 0; }

    bool contains(bits k) const { return rest_.contains(k); }
    spot find(bits k) const { return of(rest_.find(k)); }
    template<bool Inclusive> spot bound(bits k) const { return of(rest_.template bound<Inclusive>(k)); }
    spot first() const { return of(rest_.first()); }
    spot next(const spot& s) const { return of(rest_.next(in(s))); }
    spot before(bits k) const { return of(rest_.before(k)); }
    spot last() const { return of(rest_.last()); }
    bits key(const spot& s) const noexcept { return rest_.key(in(s)); }
    Mapped& value(const spot& s) const noexcept requires is_map { return *rest_.value(in(s)); }
    template<class F>
    void walk(const spot& s, const bits* hi, F f) const { if (!s.at_end()) rest_.walk(in(s), hi, f); }

    template<class... Args>
    std::pair<spot, bool> add(bits k, Args&&... args) {
        const auto [p, added] = rest_.insert(k, std::forward<Args>(args)...);
        return {of(p), added};
    }
    bool remove(bits k) { return rest_.erase(k); }
    void reserve(std::size_t) {}
    void clear() noexcept { rest_.clear(); }
    void copy(const tree_core& o) { rest_ = o.rest_; }
    void steal(tree_core& o) noexcept { rest_ = std::move(o.rest_); }
    void set_allocator(const Allocator& alloc) {
        std::destroy_at(&rest_);
        std::construct_at(&rest_, alloc);
        alloc_ = alloc;
    }
    bool valid() const { return true; }
};

} // namespace vibes::detail
