#pragma once

#include <stdexcept>

// Exceptions, for programs built with or without them. With -fno-exceptions, a
// block after VIBES_TRY just runs, and what would throw prints its message and
// ends the program.
#if defined(__cpp_exceptions)
#define VIBES_TRY try
#define VIBES_CATCH(...) catch (__VA_ARGS__)
#define VIBES_THROW_AGAIN throw
#else
#include <cstdio>
#include <cstdlib>
#define VIBES_TRY if (true)
#define VIBES_CATCH(...) if (false)
#define VIBES_THROW_AGAIN static_cast<void>(0)
#endif

namespace vibes::detail {

template<class Error>
[[noreturn, gnu::cold, gnu::noinline]] void fail(const char* what) {
#if defined(__cpp_exceptions)
    throw Error(what);
#else
    std::fputs(what, stderr);
    std::fputc('\n', stderr);
    std::abort();
#endif
}

} // namespace vibes::detail
