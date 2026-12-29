#pragma once

#include <cstddef>

// With VIBES_CHECK_POINTERS, the fast types move their elements to new memory at
// every change, not only when they happen to run out of room (hash tables: at every
// insertion, since an erasure moves nothing there). AddressSanitizer
// then reports a pointer that was kept over a change the first time it is used.
// Define it for the whole program or not at all. It is slow, and only for tests.
namespace vibes::detail {

#ifdef VIBES_CHECK_POINTERS
inline constexpr bool always_move = true;

// Large containers move only now and then, or a test could take forever.
class move_pace {
    std::size_t waited_ = 0;

public:
    // Whether to move n nodes now.
    bool due(std::size_t n) noexcept {
        if (++waited_ * 256 < n) return false;
        waited_ = 0;
        return true;
    }
};
#else
inline constexpr bool always_move = false;

struct move_pace {
    static constexpr bool due(std::size_t) noexcept { return false; }
};
#endif

} // namespace vibes::detail
