#pragma once

#include "inline_core.hpp"

// Where a distribution-aware container keeps the keys that its distribution did not
// expect: the B- tree of fastfastset, with the few extra calls that a container
// around it needs.
namespace vibes::detail {

template<class Bits, class Mapped, class Allocator>
class rest_tree : public bminus::inline_core<Bits, Mapped, std::less<Bits>, Allocator> {
    using core = bminus::inline_core<Bits, Mapped, std::less<Bits>, Allocator>;
    static constexpr bminus::index nowhere = bminus::nowhere;

public:
    using typename core::cursor;
    struct place {
        bminus::index leaf = nowhere;
        int pos = 0;
        explicit operator bool() const noexcept { return leaf != nowhere; }
    };

    using core::core;

    Bits key(place p) const noexcept { return this->tree_.keys(p.leaf)[p.pos]; }
    Mapped* value(place p) const noexcept requires(core::is_map) { return this->value_at(p.leaf, p.pos); }

    place find(Bits k) const {
        place p;
        p.leaf = this->tree_.lookup(k, this->comp_, p.pos);
        return p;
    }
    template<bool Inclusive>
    place bound(Bits k) const { return of(core::template bound<Inclusive>(k)); }
    place before(Bits k) const { // The last key less than k.
        if (const place p = first(); !p || key(p) >= k) return {};
        cursor c = core::template bound<false>(k);
        this->tree_.retreat(c);
        return of(c);
    }
    place first() const { cursor c; this->tree_.first(c); return of(c); }
    place last() const { cursor c; this->tree_.last(c); return of(c); }
    place next(place p) const {
        if (p.pos + 1 < this->tree_.count(p.leaf)) return {p.leaf, p.pos + 1};
        return bound<true>(key(p));
    }

    // To walk in order. leaf is nowhere at the end.
    cursor start(Bits from) const { return core::template bound<false>(from); }
    cursor start() const { cursor c; this->tree_.first(c); return c; }
    using core::step;
    // Call f(bits), or f(bits, value), from p on, up to but not including hi if there is one.
    template<class F>
    void walk(place p, const Bits* hi, F& f) const {
        if (!p || (hi && key(p) >= *hi)) return;
        core::run(core::template bound<false>(key(p)), hi ? core::template bound<false>(*hi) : core::past_end(), f);
    }

    template<class... Args>
    std::pair<place, bool> insert(Bits k, Args&&... args) {
        cursor c;
        const bool added = this->add(c, k, std::forward<Args>(args)...);
        return {of(c), added};
    }
    // Insert k, which is not there. If memory runs out, m keeps its value.
    void insert_moved(Bits k, Mapped& m) {
        cursor c;
        if (this->tree_.small()) {
            this->tree_.find_few(c.pos, k, this->comp_);
            place_few(c, std::move(k), std::move(m));
            return;
        }
        this->tree_.locate(c, k, this->comp_);
        this->tree_.prepare(this->alloc_, c);
        place_at(c, std::move(k), std::move(m));
    }
    // k comes after every other key.
    void append(cursor& c, bool& known, Bits k, Mapped&& m) {
        if (this->tree_.small()) {
            c.pos = static_cast<int>(this->size());
            known = place_few(c, std::move(k), std::move(m));
            return;
        }
        if (!known) this->tree_.last(c);
        c.pos += !this->empty();
        this->tree_.prepare(this->alloc_, c);
        known = this->place_at(c, std::move(k), std::move(m));
    }
    bool erase(Bits k) { return this->remove(k) != 0; }

private:
    static place of(const cursor& c) noexcept { return {c.leaf, c.leaf == nowhere ? 0 : c.pos}; }
    // The same without a tree, or when this element makes it one.
    bool place_few(cursor& c, Bits&& k, Mapped&& m) {
        c.leaf = 0;
        if (this->tree_.prepare_few(this->alloc_)) {
            this->tree_.prepare(this->alloc_, c);
            return place_at(c, std::move(k), std::move(m));
        }
        this->tree_.insert_few(c.pos, std::move(k), std::move(m));
        return false;
    }
    bool place_at(cursor& c, Bits&& k, Mapped&& m) noexcept { return core::place(c, std::move(k), std::move(m)); }
};

// Where an element is. pos and leaf mean what each core says.
struct spot {
    static constexpr std::size_t end = ~std::size_t{0};
    std::size_t where = end;
    int pos = 0;
    bminus::index leaf = bminus::nowhere;
    bool at_end() const noexcept { return where == end; }
    friend bool operator==(const spot&, const spot&) = default;
};

// Memory ran out while the values of from moved to to in order. Move them back.
template<class Core>
void give_back(const Core& from, const Core& to) noexcept {
    if constexpr (Core::is_map && !Core::all_plain) {
        spot s = from.first();
        to.walk(to.first(), nullptr, [&](auto, auto& value) {
            auto& old = from.value(s);
            std::destroy_at(std::addressof(old));
            std::construct_at(std::addressof(old), std::move(value));
            s = from.next(s);
        });
    }
}

} // namespace vibes::detail
