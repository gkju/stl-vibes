#pragma once

#include "algorithm.hpp"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace vibes {

// Contiguous storage, including for bool. Only [data_, data_ + size_) is live.
template<class T>
class vector {
public:
    using value_type = T;
    using allocator_type = std::allocator<T>;
    using size_type = std::size_t;
    using difference_type = std::ptrdiff_t;
    using reference = T&;
    using const_reference = const T&;
    using pointer = T*;
    using const_pointer = const T*;
    using iterator = T*;
    using const_iterator = const T*;
    using reverse_iterator = std::reverse_iterator<iterator>;
    using const_reverse_iterator = std::reverse_iterator<const_iterator>;

    vector() noexcept = default;

    explicit vector(size_type n) : vector() {
        allocate_empty(n);
        std::uninitialized_value_construct_n(data_, n);
        size_ = n;
    }

    vector(size_type n, const T& value) : vector() {
        allocate_empty(n);
        std::uninitialized_fill_n(data_, n, value);
        size_ = n;
    }

    template<std::input_iterator It>
    vector(It first, It last) : vector() {
        if constexpr (std::forward_iterator<It>) {
            allocate_empty(static_cast<size_type>(std::distance(first, last)));
            std::uninitialized_copy(first, last, data_);
            size_ = capacity_;
        } else {
            for (; first != last; ++first) emplace_back(*first);
        }
    }

    vector(std::initializer_list<T> init) : vector(init.begin(), init.end()) {}
    vector(const vector& other) : vector(other.begin(), other.end()) {}
    vector(vector&& other) noexcept { swap(other); }

    ~vector() {
        clear();
        if (data_) allocator_type{}.deallocate(data_, capacity_);
    }

    vector& operator=(const vector& other) {
        if (this != &other) vector(other).swap(*this);
        return *this;
    }

    vector& operator=(vector&& other) noexcept {
        if (this != &other) vector(std::move(other)).swap(*this);
        return *this;
    }

    vector& operator=(std::initializer_list<T> init) {
        assign(init);
        return *this;
    }

    void assign(size_type n, const T& value) { vector(n, value).swap(*this); }
    template<std::input_iterator It>
    void assign(It first, It last) { vector(first, last).swap(*this); }
    void assign(std::initializer_list<T> init) { assign(init.begin(), init.end()); }

    allocator_type get_allocator() const noexcept { return {}; }
    pointer data() noexcept { return data_; }
    const_pointer data() const noexcept { return data_; }
    iterator begin() noexcept { return data_; }
    const_iterator begin() const noexcept { return data_; }
    const_iterator cbegin() const noexcept { return begin(); }
    iterator end() noexcept { return data_ + size_; }
    const_iterator end() const noexcept { return data_ + size_; }
    const_iterator cend() const noexcept { return end(); }
    reverse_iterator rbegin() noexcept { return reverse_iterator(end()); }
    const_reverse_iterator rbegin() const noexcept { return const_reverse_iterator(end()); }
    const_reverse_iterator crbegin() const noexcept { return rbegin(); }
    reverse_iterator rend() noexcept { return reverse_iterator(begin()); }
    const_reverse_iterator rend() const noexcept { return const_reverse_iterator(begin()); }
    const_reverse_iterator crend() const noexcept { return rend(); }

    reference operator[](size_type i) noexcept { return data_[i]; }
    const_reference operator[](size_type i) const noexcept { return data_[i]; }
    reference at(size_type i) {
        if (i >= size_) throw std::out_of_range("vibes::vector::at");
        return data_[i];
    }
    const_reference at(size_type i) const {
        if (i >= size_) throw std::out_of_range("vibes::vector::at");
        return data_[i];
    }
    reference front() noexcept { return data_[0]; }
    const_reference front() const noexcept { return data_[0]; }
    reference back() noexcept { return data_[size_ - 1]; }
    const_reference back() const noexcept { return data_[size_ - 1]; }

    [[nodiscard]] bool empty() const noexcept { return size_ == 0; }
    size_type size() const noexcept { return size_; }
    size_type capacity() const noexcept { return capacity_; }
    size_type max_size() const noexcept {
        return static_cast<size_type>(std::numeric_limits<difference_type>::max()) / sizeof(T);
    }

    void reserve(size_type n) {
        if (n > capacity_) rebuild(n, 0, 0, [](pointer) {});
    }

    void shrink_to_fit() {
        if (empty()) vector().swap(*this);
        else if (size_ < capacity_) rebuild(size_, 0, 0, [](pointer) {});
    }

    void resize(size_type n) {
        resize_impl(n, [&](pointer p) { std::uninitialized_value_construct_n(p, n - size_); });
    }

    void resize(size_type n, const T& value) {
        resize_impl(n, [&](pointer p) { std::uninitialized_fill_n(p, n - size_, value); });
    }

    template<class... Args>
    reference emplace_back(Args&&... args) {
        if (size_ == capacity_) {
            rebuild(growth(1), size_, 1, [&](pointer p) {
                std::construct_at(p, std::forward<Args>(args)...);
            });
        } else {
            std::construct_at(end(), std::forward<Args>(args)...);
            ++size_;
        }
        return back();
    }

    void push_back(const T& value) { emplace_back(value); }
    void push_back(T&& value) { emplace_back(std::move(value)); }
    void pop_back() noexcept { std::destroy_at(data_ + --size_); }

    template<class... Args>
    iterator emplace(const_iterator pos, Args&&... args) {
        const size_type i = pos - cbegin();
        if (i == size_) {
            emplace_back(std::forward<Args>(args)...);
        } else if (size_ == capacity_) {
            rebuild(growth(1), i, 1, [&](pointer p) {
                std::construct_at(p, std::forward<Args>(args)...);
            });
        } else {
            T value(std::forward<Args>(args)...);
            std::construct_at(end(), std::move_if_noexcept(back()));
            ++size_;
            std::move_backward(begin() + i, end() - 2, end() - 1);
            data_[i] = std::move(value);
        }
        return begin() + i;
    }

    iterator insert(const_iterator pos, const T& value) { return emplace(pos, value); }
    iterator insert(const_iterator pos, T&& value) { return emplace(pos, std::move(value)); }

    iterator insert(const_iterator pos, size_type n, const T& value) {
        return insert_block(pos - cbegin(), n, [&](pointer p) {
            std::uninitialized_fill_n(p, n, value);
        });
    }

    template<std::input_iterator It>
    iterator insert(const_iterator pos, It first, It last) {
        if constexpr (std::forward_iterator<It>) {
            return insert_block(pos - cbegin(), std::distance(first, last), [&](pointer p) {
                std::uninitialized_copy(first, last, p);
            });
        } else {
            vector incoming(first, last);
            return insert_block(pos - cbegin(), incoming.size(), [&](pointer p) {
                relocate(incoming.begin(), incoming.size(), p);
            });
        }
    }

    iterator insert(const_iterator pos, std::initializer_list<T> init) {
        return insert(pos, init.begin(), init.end());
    }

    iterator erase(const_iterator pos) { return erase(pos, pos + 1); }
    iterator erase(const_iterator first, const_iterator last) {
        auto result = begin() + (first - cbegin());
        if (first != last) {
            auto tail = std::move(begin() + (last - cbegin()), end(), result);
            std::destroy(tail, end());
            size_ -= last - first;
        }
        return result;
    }

    void clear() noexcept {
        std::destroy_n(data_, size_);
        size_ = 0;
    }

    void swap(vector& other) noexcept {
        std::swap(data_, other.data_);
        std::swap(size_, other.size_);
        std::swap(capacity_, other.capacity_);
    }

    friend void swap(vector& a, vector& b) noexcept { a.swap(b); }
    friend bool operator==(const vector& a, const vector& b) {
        return a.size_ == b.size_ && std::equal(a.begin(), a.end(), b.begin());
    }
    friend auto operator<=>(const vector& a, const vector& b) {
        return std::lexicographical_compare_three_way(a.begin(), a.end(), b.begin(), b.end());
    }

private:
    pointer data_ = nullptr;
    size_type size_ = 0;
    size_type capacity_ = 0;

    void allocate_empty(size_type n) {
        if (n > max_size()) throw std::length_error("vibes::vector capacity");
        if (n != 0) data_ = allocator_type{}.allocate(n);
        capacity_ = n;
    }

    size_type growth(size_type extra) const {
        if (extra > max_size() - size_) throw std::length_error("vibes::vector growth");
        const auto doubled = capacity_ > max_size() / 2 ? max_size() : 2 * capacity_;
        return std::max(size_ + extra, doubled);
    }

    static void relocate(pointer src, size_type n, pointer dst) {
        if (!n) return;
        if constexpr (std::is_nothrow_move_constructible_v<T> || !std::is_copy_constructible_v<T>)
            std::uninitialized_move_n(src, n, dst);
        else
            std::uninitialized_copy_n(src, n, dst);
    }

    // Construct the incoming elements before moving anything they might reference.
    // Once the prefix is complete, next owns a contiguous range and cleans up on failure.
    template<class Build>
    void rebuild(size_type capacity, size_type pos, size_type n, Build build) {
        vector next;
        next.allocate_empty(capacity);
        build(next.data_ + pos);
        try {
            relocate(data_, pos, next.data_);
        } catch (...) {
            std::destroy_n(next.data_ + pos, n);
            throw;
        }
        next.size_ = pos + n;
        relocate(data_ + pos, size_ - pos, next.end());
        next.size_ = size_ + n;
        swap(next);
    }

    template<class Build>
    iterator insert_block(size_type i, size_type n, Build build) {
        if (n > capacity_ - size_) {
            rebuild(growth(n), i, n, build);
        } else if (n != 0) {
            const auto old_end = end();
            build(old_end);
            size_ += n;
            std::rotate(begin() + i, old_end, end());
        }
        return begin() + i;
    }

    template<class Build>
    void resize_impl(size_type n, Build build) {
        if (n < size_) {
            std::destroy(data_ + n, end());
        } else if (n > capacity_) {
            rebuild(growth(n - size_), size_, n - size_, build);
            return;
        } else if (n > size_) {
            build(end());
        }
        size_ = n;
    }
};

template<std::input_iterator It>
vector(It, It) -> vector<std::iter_value_t<It>>;

template<class T, class U>
typename vector<T>::size_type erase(vector<T>& values, const U& value) {
    auto tail = vibes::remove(values.begin(), values.end(), value);
    const auto removed = values.end() - tail;
    values.erase(tail, values.end());
    return removed;
}

template<class T, class P>
typename vector<T>::size_type erase_if(vector<T>& values, P pred) {
    auto tail = vibes::remove_if(values.begin(), values.end(), pred);
    const auto removed = values.end() - tail;
    values.erase(tail, values.end());
    return removed;
}

} // namespace vibes
