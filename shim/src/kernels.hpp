#pragma once

#include <cstddef>

namespace vibes_shim __attribute__((visibility("hidden"))) {

enum class call {
    sort, find, count, mismatch, adjacent_find, min_element, max_element,
    remove, remove_copy, unique, unique_copy, replace, accumulate, size
};

extern int mode;
void add_call(call c, std::size_t n);

} // namespace vibes_shim
