#pragma once

#include <exception>
#include <new>
#include <stdexcept>
#include <type_traits>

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
    static_assert(std::is_same_v<Error, std::out_of_range> || std::is_same_v<Error, std::length_error>);
#if defined(__cpp_exceptions)
    throw Error(what);
#elif defined(__GLIBCXX__)
    // Throws from inside libstdc++. If only some files of a program are built without exceptions, the linker may keep
    // this version for all of them, and the others can still catch the error.
    if constexpr (std::is_same_v<Error, std::out_of_range>) std::__throw_out_of_range(what);
    else std::__throw_length_error(what);
#else
    std::fputs(what, stderr);
    std::fputc('\n', stderr);
    std::abort();
#endif
}

// Calls an algorithm with an execution policy. Exceptions of the caller's functions have to end
// the program there. Libstdc++ lets them out of some. Only running out of memory may be reported.
template<class F>
decltype(auto) or_terminate(F f) {
#if defined(__cpp_exceptions)
    try { return f(); }
    catch (const std::bad_alloc&) { throw; }
    catch (...) { std::terminate(); }
#else
    return f();
#endif
}

} // namespace vibes::detail
