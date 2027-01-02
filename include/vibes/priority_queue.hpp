#pragma once

#include "detail/guides.hpp"
#include "detail/queue_store.hpp"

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
// For other types, vibes::by names the part that decides, if that is a number, a pointer or
// a pair, tuple or array of them of up to 64 bits:
//
//     vibes::priority_queue<event, std::vector<event>, vibes::by<&event::time, std::greater<>>> queue;
//
// The heap then holds the keys, and the elements stay in one place until they leave. As in
// std::priority_queue, elements with equal keys leave in any order, but not in the same one.
// Such a queue holds up to 4,294,967,295 elements.
//
// Without vibes::by, elements come out in the same order as from std::priority_queue. Only -0.0 and 0.0,
// which are equal, may trade places. The one difference in the interface is that a class
// derived from a queue of the first kind has no protected members 'c' and 'comp'.

namespace vibes {
namespace detail::queue {

#if VIBES_VECTOR_QUEUE
template<class A, class Container>
concept allocator_for = std::uses_allocator_v<Container, A>;

template<class T, class Container, class Compare, class... Choice>
class vector_queue {
    using store = queue::store<T, Compare>;
    using allocator = typename Container::allocator_type;

    run_heap<typename store::code, Choice...> heap_;
    store store_;

    VIBES_SORT_INLINE void read_top() {
        store_.show(heap_.first());
        if constexpr (store::owns) store_.expect(heap_.ahead(4));
    }
    // Fill an empty queue with n elements.
    template<class Next>
    void assign(std::size_t n, Next next) {
        if constexpr (store::owns) {
            store_.clear();
            store_.reserve(n);
            VIBES_TRY {
                heap_.assign(n, [&] { return store_.put(next(), heap_); });
            } VIBES_CATCH(...) {
                store_.clear(true);
                VIBES_THROW_AGAIN;
            }
        } else heap_.assign(n, [&] { return store_.put(next(), heap_); });
        read_top();
    }
    template<class U>
    VIBES_SORT_INLINE void add(U&& x) {
        const auto code = store_.put(std::forward<U>(x), heap_);
        if constexpr (store::owns) {
            VIBES_TRY {
                if (heap_.push(code)) read_top();
            } VIBES_CATCH(...) {
                // As with std, x still has its value.
                if constexpr (std::is_same_v<U, T> && std::is_nothrow_move_assignable_v<T>) x = std::move(store_.at(code));
                store_.drop(code);
                VIBES_THROW_AGAIN;
            }
        } else if (heap_.push(code)) read_top();
    }
    void take(const Container& c) {
        if (!c.empty()) assign(c.size(), [at = c.data()]() mutable -> const T& { return *at++; });
    }
    void take(Container&& c) {
        Container moved(std::move(c));
        if (!moved.empty()) assign(moved.size(), [at = moved.data()]() mutable -> T&& { return std::move(*at++); });
    }
    template<class I, class S>
    void take(I first, S last) {
        if constexpr (std::forward_iterator<I> && std::sized_sentinel_for<S, I>) {
            if (first == last) return;
            assign(static_cast<std::size_t>(last - first), [&] {
                T x(*first);
                ++first;
                return x;
            });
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
    vector_queue(const vector_queue&) requires (!store::owns) = default;
    vector_queue(const vector_queue& o) requires store::owns : heap_(o.heap_) {
        store_.copy(o.store_, heap_);
    }
    vector_queue(vector_queue&& o) noexcept { swap(o); }
    vector_queue& operator=(const vector_queue& o) {
        vector_queue copy(o);
        swap(copy);
        return *this;
    }
    vector_queue& operator=(vector_queue&& o) noexcept {
        vector_queue taken(std::move(o));
        swap(taken);
        return *this;
    }
    ~vector_queue() { if constexpr (store::owns) store_.destroy(heap_); }

    // The comparison has no state, and the allocator is always std::allocator.
    explicit vector_queue(const Compare&) {}
    vector_queue(const Compare&, const Container& c) { take(c); }
    vector_queue(const Compare&, Container&& c) { take(std::move(c)); }
    // A range can throw after some pushes. Delegate so the destructor drops
    // the elements already in the heap.
    template<std::input_iterator I>
    vector_queue(I first, I last, const Compare& = Compare()) : vector_queue() { take(std::move(first), std::move(last)); }
    template<std::input_iterator I>
    vector_queue(I first, I last, const Compare& comp, const Container& c) : vector_queue(comp, c) { append(std::move(first), std::move(last)); }
    template<std::input_iterator I>
    vector_queue(I first, I last, const Compare& comp, Container&& c) : vector_queue(comp, std::move(c)) { append(std::move(first), std::move(last)); }

    // Deduce the allocator so {} can still name the comparator or container.
    // The allocator is stateless but converting the argument to it can throw.
    template<allocator_for<Container> A>
    explicit vector_queue(const A& a) { [[maybe_unused]] const allocator& alloc = a; }
    template<allocator_for<Container> A>
    vector_queue(const Compare&, const A& a) : vector_queue(a) {}
    template<allocator_for<Container> A>
    vector_queue(const Compare&, const Container& c, const A& a) : vector_queue(a) { take(c); }
    template<allocator_for<Container> A>
    vector_queue(const Compare&, Container&& c, const A& a) : vector_queue(a) { take(std::move(c)); }
    template<allocator_for<Container> A>
    vector_queue(const vector_queue& o, const A& a) : vector_queue(a) { *this = o; }
    template<allocator_for<Container> A>
    vector_queue(vector_queue&& o, const A& a) noexcept(std::is_nothrow_convertible_v<const A&, const allocator&>) : vector_queue(a) { swap(o); }
    template<std::input_iterator I, allocator_for<Container> A>
    vector_queue(I first, I last, const A& a) : vector_queue(a) { take(std::move(first), std::move(last)); }
    template<std::input_iterator I, allocator_for<Container> A>
    vector_queue(I first, I last, const Compare&, const A& a) : vector_queue(std::move(first), std::move(last), a) {}
    template<std::input_iterator I, allocator_for<Container> A>
    vector_queue(I first, I last, const Compare& comp, const Container& c, const A& a) : vector_queue(comp, c, a) { append(std::move(first), std::move(last)); }
    template<std::input_iterator I, allocator_for<Container> A>
    vector_queue(I first, I last, const Compare& comp, Container&& c, const A& a) : vector_queue(comp, std::move(c), a) { append(std::move(first), std::move(last)); }

#ifdef __cpp_lib_containers_ranges
    template<elements_of<T> R>
    vector_queue(std::from_range_t, R&& range, const Compare& = Compare()) : vector_queue() { push_range(std::forward<R>(range)); }
    template<elements_of<T> R, allocator_for<Container> A>
    vector_queue(std::from_range_t, R&& range, const Compare&, const A& a) : vector_queue(std::from_range, std::forward<R>(range), a) {}
    template<elements_of<T> R, allocator_for<Container> A>
    vector_queue(std::from_range_t, R&& range, const A& a) : vector_queue(a) { push_range(std::forward<R>(range)); }
    template<elements_of<T> R>
    void push_range(R&& range) { append(std::ranges::begin(range), std::ranges::end(range)); }
#endif

    [[nodiscard]] bool empty() const noexcept { return heap_.empty(); }
    [[nodiscard]] size_type size() const noexcept { return heap_.size(); }
    [[nodiscard]] const_reference top() const noexcept { return store_.first(); }

    VIBES_SORT_INLINE void push(const value_type& x) { add(x); }
    VIBES_SORT_INLINE void push(value_type&& x) { add(std::move(x)); }
    template<class... Args>
    void emplace(Args&&... args) { add(value_type(std::forward<Args>(args)...)); }
    void pop() {
        heap_.pop();
        if constexpr (store::owns) store_.drop_first();
        if (!heap_.empty()) read_top();
        else if constexpr (store::owns) store_.clear();
    }
    void swap(vector_queue& o) noexcept {
        heap_.swap(o.heap_);
        if constexpr (store::owns) store_.swap(o.store_);
        else std::swap(store_, o.store_);
    }
};

#endif // VIBES_VECTOR_QUEUE

template<class T, class Container, class Compare>
struct pick_queue {
#ifdef VIBES_DROP_IN_PRIORITY_QUEUE
    using type = std::__standard_priority_queue<T, Container, Compare>;
#else
    using type = std::priority_queue<T, Container, Compare>;
#endif
};
#if VIBES_VECTOR_QUEUE
template<class T, class Compare> requires(!std::same_as<T, bool> && !std::is_void_v<store<T, Compare>>) // vector<bool> is special.
struct pick_queue<T, std::vector<T>, Compare> { using type = vector_queue<T, std::vector<T>, Compare>; };
#endif

// The container that deduction picks for elements T and an allocator of any type.
template<class T, guides::allocator A>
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

template<detail::guides::not_allocator Compare, detail::guides::not_allocator Container>
priority_queue(Compare, Container) -> priority_queue<typename Container::value_type, Container, Compare>;
template<std::input_iterator I, detail::guides::not_allocator Compare = std::less<std::iter_value_t<I>>, detail::guides::not_allocator Container = std::vector<std::iter_value_t<I>>>
priority_queue(I, I, Compare = Compare(), Container = Container()) -> priority_queue<std::iter_value_t<I>, Container, Compare>;
template<detail::guides::not_allocator Compare, class Container, class A> requires std::uses_allocator_v<Container, A>
priority_queue(Compare, Container, A) -> priority_queue<typename Container::value_type, Container, Compare>;
template<std::input_iterator I, detail::guides::allocator A>
priority_queue(I, I, A) -> priority_queue<std::iter_value_t<I>, detail::queue::vector_with<std::iter_value_t<I>, A>>;
template<std::input_iterator I, detail::guides::not_allocator Compare, detail::guides::allocator A>
priority_queue(I, I, Compare, A) -> priority_queue<std::iter_value_t<I>, detail::queue::vector_with<std::iter_value_t<I>, A>, Compare>;
template<std::input_iterator I, detail::guides::not_allocator Compare, class Container, class A> requires std::uses_allocator_v<Container, A>
priority_queue(I, I, Compare, Container, A) -> priority_queue<typename Container::value_type, Container, Compare>;
#ifdef __cpp_lib_containers_ranges
template<std::ranges::input_range R, detail::guides::not_allocator Compare = std::less<std::ranges::range_value_t<R>>>
priority_queue(std::from_range_t, R&&, Compare = Compare()) -> priority_queue<std::ranges::range_value_t<R>, std::vector<std::ranges::range_value_t<R>>, Compare>;
template<std::ranges::input_range R, detail::guides::not_allocator Compare, detail::guides::allocator A>
priority_queue(std::from_range_t, R&&, Compare, A) -> priority_queue<std::ranges::range_value_t<R>, detail::queue::vector_with<std::ranges::range_value_t<R>, A>, Compare>;
template<std::ranges::input_range R, detail::guides::allocator A>
priority_queue(std::from_range_t, R&&, A) -> priority_queue<std::ranges::range_value_t<R>, detail::queue::vector_with<std::ranges::range_value_t<R>, A>>;
#endif

} // namespace vibes

template<class T, class Container, class Compare, class A>
struct std::uses_allocator<vibes::priority_queue<T, Container, Compare>, A> : std::uses_allocator<Container, A>::type {};
