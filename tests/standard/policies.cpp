// A function that throws inside a call with an execution policy must end the program, whatever
// the policy. Each call runs in a process of its own.
#include <vibes/algorithm.hpp>
#include <vibes/numeric.hpp>

#include <csignal>
#include <cstdio>
#include <exception>
#include <vector>

#if defined(__cpp_lib_execution) && defined(__cpp_exceptions) && __has_include(<sys/wait.h>)
#include <execution>
#include <sys/wait.h>
#include <unistd.h>

namespace {

int errors = 0;
constexpr int ended = 5;

template<class F>
void ends(const char* what, F f) {
    std::fflush(stdout);
    const pid_t child = fork();
    if (!child) {
        if (!std::freopen("/dev/null", "w", stderr)) _exit(4);
        // With a status of our own, because an emulator can turn a signal into any other.
        std::set_terminate([] { _exit(ended); });
        std::signal(SIGSEGV, [](int) { _exit(ended); }); // Built with Clang, some of libstdc++'s parallel sorts crash instead.
        try { f(); } catch (...) { _exit(2); }
        _exit(3);
    }
    int status = 0;
    waitpid(child, &status, 0);
    if (WIFSIGNALED(status) || WEXITSTATUS(status) == ended) return;
    if (WEXITSTATUS(status) == 2) std::printf("%s let the exception out\n", what);
    else if (WEXITSTATUS(status) == 3) std::printf("%s did not end the program\n", what);
    else std::printf("%s ended with status %d\n", what, WEXITSTATUS(status));
    ++errors;
}
#define ENDS(name, ...) ends(#name, [&] { (void)vibes::name(policy, __VA_ARGS__); })

template<class Policy>
void all(const Policy& policy) {
    std::vector<int> v(3000, 1), out(3000), out2(3000);
    const auto b = v.begin(), e = v.end(), o = out.begin(), half = b + 1500;
    const auto f = [](auto&&...) -> int { throw 1; };
    ENDS(adjacent_find, b, e, f);
    ENDS(all_of, b, e, f);
    ENDS(any_of, b, e, f);
    ENDS(none_of, b, e, f);
    ENDS(copy_if, b, e, o, f);
    ENDS(count_if, b, e, f);
    ENDS(equal, b, e, b, f);
    ENDS(find_end, b, e, b, b + 2, f);
    ENDS(find_first_of, b, e, b, b + 2, f);
    ENDS(find_if, b, e, f);
    ENDS(find_if_not, b, e, f);
    ENDS(for_each, b, e, f);
    ENDS(for_each_n, b, 3000, f);
    ENDS(generate, b, e, f);
    ENDS(generate_n, b, 3000, f);
    ENDS(includes, b, e, b, e, f);
    ENDS(inplace_merge, b, half, e, f);
    ENDS(is_heap, b, e, f);
    ENDS(is_heap_until, b, e, f);
    ENDS(is_partitioned, b, e, f);
    ENDS(is_sorted, b, e, f);
    ENDS(is_sorted_until, b, e, f);
    ENDS(lexicographical_compare, b, e, b, e, f);
    ENDS(max_element, b, e, f);
    ENDS(min_element, b, e, f);
    ENDS(minmax_element, b, e, f);
    ENDS(merge, b, half, half, e, o, f);
    ENDS(mismatch, b, e, b, f);
    ENDS(nth_element, b, half, e, f);
    ENDS(partial_sort, b, half, e, f);
    ENDS(partial_sort_copy, b, e, o, out.end(), f);
    ENDS(partition, b, e, f);
    ENDS(partition_copy, b, e, o, out2.begin(), f);
    ENDS(remove_if, b, e, f);
    ENDS(remove_copy_if, b, e, o, f);
    ENDS(replace_if, b, e, f, 1);
    ENDS(replace_copy_if, b, e, o, f, 1);
    ENDS(search, b, e, b, b + 2, f);
    ENDS(search_n, b, e, 3, 1, f);
    ENDS(set_difference, b, e, b, e, o, f);
    ENDS(set_intersection, b, e, b, e, o, f);
    ENDS(set_symmetric_difference, b, e, b, e, o, f);
    ENDS(set_union, b, e, b, e, o, f);
    ENDS(sort, b, e, f);
    ENDS(stable_partition, b, e, f);
    ENDS(stable_sort, b, e, f);
    ENDS(transform, b, e, o, f);
    ENDS(transform, b, e, b, o, f);
    ENDS(unique, b, e, f);
    ENDS(unique_copy, b, e, o, f);
    ENDS(adjacent_difference, b, e, o, f);
    ENDS(exclusive_scan, b, e, o, 0, f);
    ENDS(inclusive_scan, b, e, o, f);
    ENDS(reduce, b, e, 0, f);
    ENDS(transform_exclusive_scan, b, e, o, 0, f, f);
    ENDS(transform_inclusive_scan, b, e, o, f, f);
    ENDS(transform_reduce, b, e, 0, f, f);
}

} // namespace

int main() {
    all(std::execution::seq);
    all(std::execution::unseq);
    all(std::execution::par);
    all(std::execution::par_unseq);
    return errors != 0;
}
#else
int main() {}
#endif
