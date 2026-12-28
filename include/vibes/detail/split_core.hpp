#pragma once

#include "../distribution.hpp"
#include "rest_tree.hpp"

#include <tuple>

// dist::split: the keys are cut into pieces that follow each other, and each piece has a
// core of its own. The first six bits of spot::where say which piece a spot is in.
namespace vibes::detail {

template<class Key, class Mapped, class Dist, class Compare, class Allocator> struct core_for;

template<class Dist> struct piece_of { using type = Dist; };
template<auto First, class Dist> struct piece_of<dist::from<First, Dist>> {
    using type = Dist;
    static constexpr auto first = First;
};

template<class Key, class Mapped, class Compare, class Allocator, class... Pieces>
class split_core {
public:
    using code = order_bits<Key, Compare>;
    using bits = typename code::bits;
    static constexpr bool is_map = !std::is_same_v<Mapped, bminus::none>;

private:
    static constexpr std::size_t count = sizeof...(Pieces);
    static_assert(count >= 2 && count <= 32, "Between 2 and 32 pieces.");
    static constexpr bool down = code::flip != 0;
    static constexpr int tag = 58;

    // Piece i in the order of the codes, which std::greater turns around.
    template<std::size_t I> using piece = piece_of<std::tuple_element_t<down ? count - 1 - I : I, std::tuple<Pieces...>>>;
    template<class> struct cores_of;
    template<std::size_t... I> struct cores_of<std::index_sequence<I...>> {
        using type = std::tuple<typename core_for<Key, Mapped, typename piece<I>::type, Compare, Allocator>::type...>;
        static type make(const Allocator& alloc) { return type(((void)I, alloc)...); }
    };
    using all = cores_of<std::make_index_sequence<count>>;

    typename all::type cores_;

    // The first code of piece I, which is not the first piece.
    template<std::size_t I>
    static bits start() noexcept {
        if constexpr (down) return static_cast<bits>(code::to(key_from<Key>(piece<I - 1>::first, false)) + 1);
        else return code::to(key_from<Key>(piece<I>::first, false));
    }
    // Call f with the piece of k. The branches are easy to predict if most keys are in one piece.
    template<std::size_t I = 0, class Self, class F>
    static decltype(auto) with(Self& self, bits k, F&& f) {
        if constexpr (I + 1 == count) return f(std::integral_constant<std::size_t, I>(), std::get<I>(self.cores_));
        else {
            if (k < start<I + 1>()) return f(std::integral_constant<std::size_t, I>(), std::get<I>(self.cores_));
            return with<I + 1>(self, k, std::forward<F>(f));
        }
    }
    template<std::size_t I = 0, class F>
    decltype(auto) at(std::size_t i, F&& f) const {
        if constexpr (I + 1 == count) return f(std::integral_constant<std::size_t, I>(), std::get<I>(cores_));
        else {
            if (i == I) return f(std::integral_constant<std::size_t, I>(), std::get<I>(cores_));
            return at<I + 1>(i, std::forward<F>(f));
        }
    }
    template<class F>
    void each(F f) const { std::apply([&](auto&... c) { (f(c), ...); }, cores_); }
    template<class F>
    void each(F f) { std::apply([&](auto&... c) { (f(c), ...); }, cores_); }
    template<class F, std::size_t... I>
    void pairs(split_core& o, F f, std::index_sequence<I...>) { (f(std::get<I>(cores_), std::get<I>(o.cores_)), ...); }

    static spot out(std::size_t i, spot s) noexcept {
        if (!s.at_end()) s.where |= i << tag;
        return s;
    }
    static std::size_t which(const spot& s) noexcept { return s.where >> tag; }
    static spot in(spot s) noexcept {
        s.where &= (std::size_t{1} << tag) - 1;
        return s;
    }
    // s of piece I, or if there is nothing, the first key behind that piece or the last before it.
    template<std::size_t I>
    spot onward(const spot& s) const {
        if (!s.at_end()) [[likely]] return out(I, s);
        if constexpr (I + 1 == count) return {};
        else return onward<I + 1>(std::get<I + 1>(cores_).first());
    }
    template<std::size_t I>
    spot backward(const spot& s) const {
        if (!s.at_end()) [[likely]] return out(I, s);
        if constexpr (I == 0) return {};
        else return backward<I - 1>(std::get<I - 1>(cores_).last());
    }
    template<std::size_t I, class F>
    void walk_from(const spot& s, const bits* hi, F& f) const {
        bool more = true;
        std::get<I>(cores_).walk(s, hi, [&](bits k, auto&... value) {
            if constexpr (std::is_same_v<decltype(f(k, value...)), bool>) return more = f(k, value...);
            else f(k, value...);
        });
        if constexpr (I + 1 < count) if (more && !(hi && *hi <= start<I + 1>())) walk_from<I + 1>(std::get<I + 1>(cores_).first(), hi, f);
    }

public:
    split_core() = default;
    explicit split_core(const Allocator& alloc) : cores_(all::make(alloc)) {}
    split_core(const split_core&) = delete;

    const Allocator& allocator() const noexcept { return std::get<0>(cores_).allocator(); }
    std::size_t size() const noexcept { std::size_t n = 0; each([&](auto& c) { n += c.size(); }); return n; }
    std::size_t outside() const noexcept { std::size_t n = 0; each([&](auto& c) { n += c.outside(); }); return n; }
    std::size_t buckets() const noexcept { std::size_t n = 0; each([&](auto& c) { n += c.buckets(); }); return n; }

    bool contains(bits k) const { return with(*this, k, [&](auto, auto& c) { return c.contains(k); }); }
    spot find(bits k) const { return with(*this, k, [&](auto i, auto& c) { return out(i, c.find(k)); }); }
    template<bool Inclusive>
    spot bound(bits k) const { return with(*this, k, [&](auto i, auto& c) { return this->template onward<i>(c.template bound<Inclusive>(k)); }); }
    spot first() const { return onward<0>(std::get<0>(cores_).first()); }
    spot next(const spot& s) const { return at(which(s), [&](auto i, auto& c) { return this->template onward<i>(c.next(in(s))); }); }
    spot before(bits k) const { return with(*this, k, [&](auto i, auto& c) { return this->template backward<i>(c.before(k)); }); }
    spot last() const { return backward<count - 1>(std::get<count - 1>(cores_).last()); }
    bits key(const spot& s) const noexcept { return at(which(s), [&](auto, auto& c) { return c.key(in(s)); }); }
    Mapped& value(const spot& s) const noexcept requires is_map { return at(which(s), [&](auto, auto& c) -> Mapped& { return c.value(in(s)); }); }

    template<class F>
    void walk(const spot& s, const bits* hi, F f) const {
        if (!s.at_end()) at(which(s), [&](auto i, auto&) { this->template walk_from<i>(in(s), hi, f); });
    }

    template<class... Args>
    std::pair<spot, bool> add(bits k, Args&&... args) {
        return with(*this, k, [&](auto i, auto& c) {
            const auto [s, added] = c.add(k, std::forward<Args>(args)...);
            return std::pair<spot, bool>(out(i, s), added);
        });
    }
    bool remove(bits k) { return with(*this, k, [&](auto, auto& c) { return c.remove(k); }); }
    // Every piece gets its share, as far as the present keys tell.
    void reserve(std::size_t n) {
        const std::size_t now = size();
        if (n > now && now) each([&](auto& c) { c.reserve(static_cast<std::size_t>(static_cast<double>(n) * static_cast<double>(c.size()) / static_cast<double>(now))); });
    }
    void clear() noexcept { each([](auto& c) { c.clear(); }); }
    void copy(const split_core& o) { pairs(const_cast<split_core&>(o), [](auto& a, const auto& b) { a.copy(b); }, std::make_index_sequence<count>()); }
    void steal(split_core& o) noexcept { pairs(o, [](auto& a, auto& b) { a.steal(b); }, std::make_index_sequence<count>()); }
    void set_allocator(const Allocator& alloc) { each([&](auto& c) { c.set_allocator(alloc); }); }

    // For the tests.
    bool valid() const { return valid_from<0>(); }
    template<std::size_t I> const auto& part() const noexcept { return std::get<I>(cores_); }

private:
    template<std::size_t I>
    bool valid_from() const {
        const auto& c = std::get<I>(cores_);
        if (!c.valid()) return false;
        if constexpr (I > 0) if (const spot s = c.first(); !s.at_end() && c.key(s) < start<I>()) return false;
        if constexpr (I + 1 < count) {
            if (const spot s = c.last(); !s.at_end() && c.key(s) >= start<I + 1>()) return false;
            return start<I + 1>() > (I ? start<(I ? I : 1)>() : bits{0}) && valid_from<I + 1>();
        } else return true;
    }
};

} // namespace vibes::detail
