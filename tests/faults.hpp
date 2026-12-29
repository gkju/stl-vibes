#pragma once

#include <cstddef>
#include <memory>
#include <new>

// An allocator that can run out of memory, and counts what is not given back.
namespace faults {

inline long live[2] = {}; // Bytes in use, by allocator id.
inline int left = -1;     // Allocations until one fails, or -1 for never.

template<class T>
struct allocator {
    using value_type = T;
    int id = 0; // Memory has to go back to an allocator with the same id.

    allocator() = default;
    explicit allocator(int i) : id(i) {}
    template<class U> allocator(const allocator<U>& o) : id(o.id) {}

    T* allocate(std::size_t n) {
        if (left >= 0 && left-- == 0) throw std::bad_alloc();
        T* p = std::allocator<T>().allocate(n);
        live[id] += static_cast<long>(n * sizeof(T));
        return p;
    }
    void deallocate(T* p, std::size_t n) {
        live[id] -= static_cast<long>(n * sizeof(T));
        std::allocator<T>().deallocate(p, n);
    }
    friend bool operator==(const allocator&, const allocator&) = default;
};

} // namespace faults
