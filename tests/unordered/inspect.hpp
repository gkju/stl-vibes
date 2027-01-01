#pragma once

#include <vibes/fast_unordered.hpp>
#include <vibes/unordered.hpp>

#include "check.hpp"

#include <map>
#include <set>

// Structural invariants, independent of the public interface.
namespace vibes::detail::hashing {
struct inspect {
    template<class T>
    static std::size_t limit(const T& t) { return t.index_.limit(); }

    // Every key is reachable from its home group: each group before its own on
    // the probe sequence has recorded that it overflowed.
    template<class Index, class HashAt>
    static void check_index(const Index& in, HashAt hash_at) {
        std::size_t n = 0;
        in.for_each([&](std::size_t pos) {
            ++n;
            const typename Index::probe p(hash_at(pos));
            std::size_t g = in.home(hash_at(pos));
            for (std::size_t step = 0; g != pos >> Index::shift;) {
                CHECK(in.overflowed(g, p));
                CHECK(++step <= in.mask_);
                g = (g + step) & in.mask_;
            }
        });
        CHECK(n == in.size_);
        CHECK(in.size_ <= in.limit_);
        CHECK(in.limit_ <= Index::limit_of(in.cells()));
        std::size_t walked = 0;
        if (n) for (std::size_t pos = in.first(); pos != npos; pos = in.next(pos)) ++walked;
        CHECK(walked == n);
    }
    template<class T>
    static void check(const T& t) requires requires { t.arena_; t.index_; } {
        if (!t.index_.allocated()) {
            CHECK(t.size() <= T::most_unplaced);
        } else check_index(t.index_, [&](std::size_t pos) {
            const auto at = *t.index_.cell(pos);
            const auto* e = at.get();
            CHECK(T::block::of(at)->live >> at.place() & 1 && T::block::of(at)->at(at.place()) == e);
            const std::uint64_t h = hash_with(t.hash_, T::key_of(e->value));
            CHECK(t.hash_of(e) == h);
            if constexpr (T::keeps_keys) CHECK(t.index_.key(pos) == T::key_of(e->value));
            return h;
        });
        CHECK(t.index_.state() == 0);
        std::size_t live = 0, open = 0;
        const typename T::block* before = nullptr;
        if (t.arena_.alone()) { // Each element has memory of its own, without the rest of a block.
            for (auto* b = t.arena_.first_; b; b = b->next) {
                CHECK(b->live == 1 && b->prev == before);
                const auto value = reinterpret_cast<std::uintptr_t>(std::addressof(b->at(0)->value));
                CHECK(value - reinterpret_cast<std::uintptr_t>(b) <= T::lone::before);
                ++live;
                before = b;
            }
            CHECK(live == t.size() && t.arena_.last_ == before);
            // Memory for the next element is left if making one has failed.
            CHECK(!t.arena_.open_ || !t.arena_.open_->live);
            return;
        }
        for (auto* b = t.arena_.first_; b; b = b->next) {
            CHECK(b->live && !(b->live & ~b->room().full) && b->prev == before && b->used() == b->live);
            open += b->live != b->room().full;
            live += static_cast<std::size_t>(std::popcount(b->live));
            before = b;
        }
        CHECK(live == t.size() && t.arena_.last_ == before);
        const typename T::block* last_open = nullptr;
        for (auto* b = t.arena_.open_; b; b = b->room().next) {
            CHECK(b->live != b->room().full && b->room().prev == last_open && b->used() == b->live);
            CHECK(b->live || !last_open);
            open -= b->live != 0;
            last_open = b;
        }
        CHECK(open == 0);
    }
    // Each group must have counted exactly the keys that passed it, up to the most a counter holds.
    template<class T>
    static void check(const T& t) {
        using index = typename T::index;
        using line = typename T::line;
        const index& in = t.index_;
        std::map<std::pair<std::byte*, unsigned>, unsigned> passed;
        std::map<std::byte*, std::size_t> in_segment;
        std::set<std::uint32_t> numbers;
        const auto counter_of = [](std::uint64_t h) {
            alignas(64) std::byte g[64];
            line::clear(g);
            line::count(g, h);
            return static_cast<unsigned>(std::countr_zero(line::marks(g)));
        };
        std::map<unsigned, std::uint64_t> kinds; // Each counter, with a hash that uses it.
        for (std::uint64_t h = 0; h < 256; ++h) kinds.emplace(counter_of(h << 14), h << 14);
        std::size_t n = 0;
        in.for_each([&](typename index::spot at) {
            ++n;
            const std::uint64_t h = hash_with(t.hash_, t.key_at(at));
            std::byte* const s = in.segment(h);
            ++in_segment[s];
            CHECK(static_cast<std::uint32_t>(t.hash_of()(at)) == static_cast<std::uint32_t>(h));
            CHECK(in.at(in.number(at, h)).g == at.g && in.holds(in.number(at, h)));
            std::size_t g = in.home(h, in.mask_), step = 0;
            for (; s + g * index::stride != at.g; g = (g + ++step) & in.mask_) {
                CHECK(step <= in.mask_);
                ++passed[{s + g * index::stride, counter_of(h)}];
            }
            if constexpr (!T::inside) {
                CHECK(numbers.insert(*index::cell_at(at)).second);
                CHECK(t.store_.holds(*index::cell_at(at)));
                CHECK(t.store_[*index::cell_at(at)].key == t.key_at(at));
            }
        });
        CHECK(n == in.size());
        std::size_t covered = 0;
        if (in.allocated()) in.each_segment([&](std::byte* s) {
            const auto& head = in.head(s);
            covered += in.span(s);
            CHECK(head.size == in_segment[s] && head.size <= head.limit && head.depth <= in.depth_);
            for (std::size_t g = 0; g <= in.mask_; ++g) {
                std::byte* const at = s + g * index::stride;
                for (const auto& [place, h] : kinds) {
                    const auto real = passed.find({at, place});
                    CHECK(line::counter(at, h) == line::most || line::counter(at, h) == (real == passed.end() ? 0 : real->second));
                }
            }
        });
        CHECK(!in.allocated() || covered == std::size_t{1} << in.depth_);
        std::size_t walked = 0;
        for (std::size_t pos = t.first().pos; pos != npos; pos = t.next(pos)) { CHECK(t.holds(pos)); ++walked; }
        CHECK(walked == n);
    }
};
} // namespace vibes::detail::hashing
