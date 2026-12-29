// The std functions that go by iterator_category, on containers whose iterators return values or
// pairs of references. With a category that is too weak, std::prev steps forward from the end.
#pragma once
#include <algorithm>
#include <iterator>
#include <type_traits>
#include <utility>
#include <vector>

// Whether they all find in c what they find in model, a std container with the same elements.
template<class C, class Model>
bool walks_backwards(const C& c, const Model& model) {
    using value = std::conditional_t<std::is_same_v<typename C::value_type, typename C::key_type>, typename C::key_type, typename C::value_type>;
    static_assert(std::is_base_of_v<std::bidirectional_iterator_tag, typename std::iterator_traits<typename C::iterator>::iterator_category>);
    static_assert(std::is_base_of_v<std::bidirectional_iterator_tag, typename std::iterator_traits<typename C::const_reverse_iterator>::iterator_category>);
    const auto same = [&](const auto& it, const auto& m) { return (it == c.end()) == (m == model.end()) && (m == model.end() || value(*it) == value(*m)); };
    const std::vector<value> all(model.begin(), model.end());
    const auto n = static_cast<std::ptrdiff_t>(all.size());
    if (std::distance(c.begin(), c.end()) != n || std::distance(c.rbegin(), c.rend()) != n) return false;
    if (std::vector<value>(c.begin(), c.end()) != all || std::vector<value>(c.rbegin(), c.rend()) != std::vector<value>(all.rbegin(), all.rend())) return false;
    for (std::ptrdiff_t back = 0; back <= n; back += back < 3 ? 1 : 1 + n / 7) {
        const auto m = std::prev(model.end(), back);
        auto it = c.end();
        std::advance(it, -back);
        if (!same(it, m) || !same(std::prev(c.end(), back), m) || !same(std::next(c.end(), -back), m)) return false;
        if (std::distance(it, c.end()) != back || std::next(it, back) != c.end()) return false;
        // A reverse iterator that steps back goes forward in c.
        if (std::prev(c.rend(), n - back) != std::next(c.rbegin(), back) || std::next(c.rbegin(), back).base() != it) return false;
        if (std::find_end(c.begin(), c.end(), it, c.end()) != (back ? it : c.end())) return false;
    }
    std::vector<value> copy(all.size());
    std::copy_backward(c.begin(), c.end(), copy.end());
    if (copy != all) return false;
    std::reverse_copy(c.begin(), c.end(), copy.rbegin());
    return copy == all;
}
