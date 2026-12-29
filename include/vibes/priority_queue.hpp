#pragma once

#include "detail/run_heap.hpp"

#include <concepts>
#include <cstddef>
#include <functional>
#include <iterator>
#include <memory>
#include <queue>
#include <ranges>
#include <type_traits>
#include <utility>
#include <vector>

// vibes::priority_queue takes the same parameters as std::priority_queue. Numbers,
// pointers, and pairs, tuples and arrays of them, of up to 128 bits and ordered by
// std::less or std::greater, are kept in a heap that uses vector instructions. Every other
// queue is std::priority_queue itself, because nobody can look into a comparison. That
// includes pairs with a pointer to your type for which you have written an operator<.
// A std::less<std::pair<int, your_type*>> of your own isn't noticed.
//
// Elements come out in the same order as from std::priority_queue. Only -0.0 and 0.0,
// which are equal, may trade places. The one difference in the interface is that a class
// derived from a queue of the first kind has no protected members 'c' and 'comp'.

namespace vibes {
namespace detail::queue {

#if VIBES_VECTOR_QUEUE
template<class T, class Container, class Compare>
class vector_queue {
    using coder = queue::coder<T, Compare>;
    using allocator = typename Container::allocator_type;

    run_heap<typename coder::code> heap_;
    T top_{}; // A copy of the first element, because top() returns a reference.

    void read_top() { top_ = coder::from(heap_.first()); }
    void take(const Container& c) {
        if (c.empty()) return;
        heap_.assign(c.size(), [at = c.data()]() mutable { return coder::to(*at++); });
        read_top();
    }
    template<class I, class S>
    void take(I first, S last) {
        if constexpr (std::forward_iterator<I> && std::sized_sentinel_for<S, I>) {
            if (first == last) return;
            heap_.assign(static_cast<std::size_t>(last - first), [&] {
                const auto code = coder::to(static_cast<T>(*first));
                ++first;
                return code;
            });
            read_top();
        } else {
            for (; first != last; ++first) emplace(*first);
        }
    }
    template<class I, class S>
    void append(I first, S last) {
        if (empty()) take(std::move(first), std::move(last));
        else for (; first != last; ++first) emplace(*first);
    }

public:
    using container_type = Container;
    using value_compare = Compare;
    using value_type = T;
    using size_type = typename Container::size_type;
    using reference = typename Container::reference;
    using const_reference = typename Container::const_reference;

    vector_queue() = default;
    vector_queue(const vector_queue&) = default;
    vector_queue(vector_queue&& o) noexcept : top_(o.top_) { heap_.swap(o.heap_); }
    vector_queue& operator=(const vector_queue&) = default;
    vector_queue& operator=(vector_queue&& o) noexcept {
        heap_ = std::move(o.heap_);
        top_ = o.top_;
        return *this;
    }

    // The comparison has no state, and the allocator is always std::allocator.
    explicit vector_queue(const Compare&) {}
    vector_queue(const Compare&, const Container& c) { take(c); }
    template<std::input_iterator I>
    vector_queue(I first, I last, const Compare& = Compare()) { take(std::move(first), std::move(last)); }
    template<std::input_iterator I>
    vector_queue(I first, I last, const Compare&, const Container& c) { take(c); append(std::move(first), std::move(last)); }

    explicit vector_queue(const allocator&) {}
    vector_queue(const Compare&, const allocator&) {}
    vector_queue(const Compare&, const Container& c, const allocator&) { take(c); }
    vector_queue(const vector_queue& o, const allocator&) : vector_queue(o) {}
    vector_queue(vector_queue&& o, const allocator&) noexcept : vector_queue(std::move(o)) {}
    template<std::input_iterator I>
    vector_queue(I first, I last, const allocator&) { take(std::move(first), std::move(last)); }
    template<std::input_iterator I>
    vector_queue(I first, I last, const Compare&, const allocator&) { take(std::move(first), std::move(last)); }
    template<std::input_iterator I>
    vector_queue(I first, I last, const Compare&, const Container& c, const allocator&) { take(c); append(std::move(first), std::move(last)); }

#ifdef __cpp_lib_containers_ranges
    template<std::ranges::input_range R>
    vector_queue(std::from_range_t, R&& range, const Compare& = Compare(), const allocator& = allocator()) { push_range(std::forward<R>(range)); }
    template<std::ranges::input_range R>
    vector_queue(std::from_range_t, R&& range, const allocator&) { push_range(std::forward<R>(range)); }
    template<std::ranges::input_range R>
    void push_range(R&& range) { append(std::ranges::begin(range), std::ranges::end(range)); }
#endif

    [[nodiscard]] bool empty() const noexcept { return heap_.empty(); }
    [[nodiscard]] size_type size() const noexcept { return heap_.size(); }
    [[nodiscard]] const_reference top() const noexcept { return top_; }

    VIBES_SORT_INLINE void push(const value_type& x) {
        if (heap_.push(coder::to(x))) read_top();
    }
    template<class... Args>
    void emplace(Args&&... args) { push(value_type(std::forward<Args>(args)...)); }
    void pop() {
        heap_.pop();
        if (!heap_.empty()) read_top();
    }
    void swap(vector_queue& o) noexcept {
        heap_.swap(o.heap_);
        std::swap(top_, o.top_);
    }
};

#endif // VIBES_VECTOR_QUEUE

template<class T, class Container, class Compare>
struct pick_queue { using type = std::priority_queue<T, Container, Compare>; };
#if VIBES_VECTOR_QUEUE
template<class T, class Compare> requires(!std::same_as<T, bool> && has_code<T, Compare>) // vector<bool> is special.
struct pick_queue<T, std::vector<T>, Compare> { using type = vector_queue<T, std::vector<T>, Compare>; };
#endif

template<class A>
concept allocates = requires(A& a) { typename A::value_type; a.allocate(std::size_t{1}); };

// The container that deduction picks for elements T and an allocator of any type.
template<class T, allocates A>
using vector_with = std::vector<T, typename std::allocator_traits<A>::template rebind_alloc<T>>;

} // namespace detail::queue

template<class T, class Container = std::vector<T>, class Compare = std::less<typename Container::value_type>>
class priority_queue : public detail::queue::pick_queue<T, Container, Compare>::type {
    using base = typename detail::queue::pick_queue<T, Container, Compare>::type;

public:
    using base::base;
    priority_queue() = default;
    template<class A> requires std::uses_allocator_v<Container, A>
    priority_queue(const priority_queue& o, const A& a) : base(static_cast<const base&>(o), a) {}
    template<class A> requires std::uses_allocator_v<Container, A>
    priority_queue(priority_queue&& o, const A& a) : base(static_cast<base&&>(o), a) {}

    void swap(priority_queue& o) noexcept(noexcept(std::declval<base&>().swap(std::declval<base&>()))) { base::swap(o); }
    friend void swap(priority_queue& a, priority_queue& b) noexcept(noexcept(a.swap(b))) { a.swap(b); }
};

template<class Compare, class Container> requires(!detail::queue::allocates<Compare> && !detail::queue::allocates<Container>)
priority_queue(Compare, Container) -> priority_queue<typename Container::value_type, Container, Compare>;
template<std::input_iterator I, class Compare = std::less<std::iter_value_t<I>>, class Container = std::vector<std::iter_value_t<I>>>
    requires(!detail::queue::allocates<Compare> && !detail::queue::allocates<Container>)
priority_queue(I, I, Compare = Compare(), Container = Container()) -> priority_queue<std::iter_value_t<I>, Container, Compare>;
template<class Compare, class Container, class A> requires(!detail::queue::allocates<Compare> && std::uses_allocator_v<Container, A>)
priority_queue(Compare, Container, A) -> priority_queue<typename Container::value_type, Container, Compare>;
template<std::input_iterator I, detail::queue::allocates A>
priority_queue(I, I, A) -> priority_queue<std::iter_value_t<I>, detail::queue::vector_with<std::iter_value_t<I>, A>>;
template<std::input_iterator I, class Compare, detail::queue::allocates A> requires(!detail::queue::allocates<Compare>)
priority_queue(I, I, Compare, A) -> priority_queue<std::iter_value_t<I>, detail::queue::vector_with<std::iter_value_t<I>, A>, Compare>;
template<std::input_iterator I, class Compare, class Container, class A> requires(!detail::queue::allocates<Compare> && std::uses_allocator_v<Container, A>)
priority_queue(I, I, Compare, Container, A) -> priority_queue<typename Container::value_type, Container, Compare>;
#ifdef __cpp_lib_containers_ranges
template<std::ranges::input_range R, class Compare = std::less<std::ranges::range_value_t<R>>> requires(!detail::queue::allocates<Compare>)
priority_queue(std::from_range_t, R&&, Compare = Compare()) -> priority_queue<std::ranges::range_value_t<R>, std::vector<std::ranges::range_value_t<R>>, Compare>;
template<std::ranges::input_range R, class Compare, detail::queue::allocates A> requires(!detail::queue::allocates<Compare>)
priority_queue(std::from_range_t, R&&, Compare, A) -> priority_queue<std::ranges::range_value_t<R>, detail::queue::vector_with<std::ranges::range_value_t<R>, A>, Compare>;
template<std::ranges::input_range R, detail::queue::allocates A>
priority_queue(std::from_range_t, R&&, A) -> priority_queue<std::ranges::range_value_t<R>, detail::queue::vector_with<std::ranges::range_value_t<R>, A>>;
#endif

} // namespace vibes

template<class T, class Container, class Compare, class A>
struct std::uses_allocator<vibes::priority_queue<T, Container, Compare>, A> : std::uses_allocator<Container, A>::type {};
