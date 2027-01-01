# Make std's containers ours, without editing code

**Experimental.** Put `drop_in.py` in front of the command that configures or runs a build. In that build, `std::map`, `std::set` and calls such as `std::sort` are ours. Nothing in the project changes.

```sh
# CMake. Once is enough: the new build folder remembers it
python3 stl-vibes/tools/drop-in/drop_in.py cmake -S project -B build-vibes
cmake --build build-vibes

# Ninja, Make and others that call the compiler by a name such as g++ or c++. Start from a clean build
python3 stl-vibes/tools/drop-in/drop_in.py ninja
```

It needs Python 3, and GCC 13 or later or Clang 18 or later, with GCC's standard library.

## What it replaces

| In `std` | Becomes | |
| --- | --- | --- |
| `map`, `multimap`, `set`, `multiset` | [`vibes::map`](../../include/vibes/map.hpp) and so on | Elements stay where they are, and the order is the same |
| `sort`, `find`, `count`, `min_element`, `accumulate` and [some others](../../shim/README.md#what-it-replaces) | Our kernels | For numbers in contiguous memory. Only on a CPU with AVX-512, checked when the program starts |
| `unordered_map`, `unordered_multimap`, `unordered_set`, `unordered_multiset` | [`vibes::unordered_map`](../../include/vibes/unordered.hpp) and so on | Only with `--unordered`, as programs that walk through one see another order |
| `priority_queue` | [`vibes::priority_queue`](../../include/vibes/priority_queue.hpp) | Only with [`--priority-queue`](#priority-queues) |

Containers with an allocator of their own stay as they are, because ours ask an allocator for more than one node at a time. It never uses our `fast` types, whose elements may move. [`switch.py`](../README.md) does that where it can prove that it's safe, but it edits the code.

## Priority queues

`std::priority_queue` stays in the standard library unless you ask for `--priority-queue`. `--keep=priority_queue` takes precedence. On AVX2 or AVX-512 the vector heap handles numbers, pointers and certain combinations of them. Custom allocators, containers and comparisons still use the standard heap. `std::queue` is unchanged.

Check small and mostly push-only queues before using this option. Both can take longer. The vector heap omits the protected members `c` and `comp`. Leave this option off for code that uses them or formats the adaptor with `std::format`.

## Options

They go before the command.

| Option | Effect |
| --- | --- |
| `--unordered` | Replace the hash tables too |
| `--priority-queue` | Also replace `std::priority_queue`. See the [limits](#priority-queues) |
| `--keep=map,set` | Leave these in `std`. `map` covers `multimap` and `set` covers `multiset` |
| `--keep-algorithms` | Leave `std::sort` and the others |
| `--native` | Compile with `-march=native`, which lets our containers use AVX-512. Floating point results may change |
| `--trust=NAME` | Link with `libNAME` although it was built without our containers |

## When it refuses

If one part of a program thinks `std::map` is ours and another thinks it's the original, they would corrupt each other's memory. So everything that exchanges containers has to be built this way, and three checks look for parts that were not:

- **Different linker names.** A function that takes or returns one of our containers has another name, so it can't be linked with the original by accident.
- **A check before each link.** A library that was built with `std`'s containers is refused if a header from outside the project mentions them. This catches the case that names miss, a class with a container inside. Boost.Program_options and GoogleTest from a Linux distribution are examples. Build such a library from source in the same build, or use `--keep`.
- **The same CPU options.** Use the same AVX-512 setting for all files. With `--priority-queue`, the AVX2 setting must also agree.

A program may also use something that ours don't have. That is a compile error, and the message names the option to use:

- a `set` whose element type is still incomplete, as in `struct Node { std::set<Node> children; };`
- code that isn't valid C++20, since every file is compiled as at least that

What no check sees: plugins loaded with `dlopen` that were built without us, a program that is linked by `gcc` or `clang` instead of `g++` or `clang++`, and a compiler that the build calls by its full path. If that is the case for all files, the command says that nothing was replaced.

## What may change without a message

- **C++20.** Files written for an older standard are compiled as C++20, and a few things mean something else there. `a == b` may call the operator with its sides swapped, `u8"x"` has another type, and code that checks `__cplusplus` takes another path. Build and test the project with `-std=c++20` first, without this command.
- **Keys that are changed in place.** Our `map` and `set` keep copies of keys for searching. If a program changes a key inside the container, for example with `const_cast`, a search still finds the old one, even if the order stays the same.
- **Orders that aren't valid**, such as `<=` or `double` keys with NaN. These are errors with `std` too, but the results differ.
- **`-ffast-math`.** It makes the CPU treat numbers too small for full precision (denormals) as zero. Our sorts and merges move numbers with floating-point instructions, so they can turn them into zeros. `std` usually keeps them.
- **Elements that swap or move the container they are in**, or move elements into it, from their own constructor or destructor. That can corrupt memory. Adding, erasing, clearing and looking up from there works, as in a cache whose elements add the ones they depend on. The [wiki](../../wiki/bminus.md) has the exact rules. Our `fast` types allow none of this, but this command never uses them.

## How it works

`drop_in.py` makes a folder in `~/.cache/stl-vibes` with a small script for each C++ compiler, puts it first in `PATH` and runs your command. The scripts start `compiler.py`, which adds the flags and calls the real compiler.

[include/bits](include/bits) has six headers with the names that libstdc++ uses inside `<map>` and the others. Each includes the original one level deeper, in `std::__standard`, and then declares `using vibes::map;` in `std`. The standard doesn't allow a program to do that. It works because libstdc++ makes room for its debug containers in the same way. The algorithms come from the [shim](../../shim/README.md), which adds overloads.

## Tried on

Unmodified sources, built with GCC 13.3 on Linux, compared with a normal build of the same version as C++20:

| Project | Result |
| --- | --- |
| [Ninja](https://github.com/ninja-build/ninja) `c81aa3f` | All 444 tests pass. Also built with its own `build.ninja`, without CMake |
| [yaml-cpp](https://github.com/jbeder/yaml-cpp) `fce6a3c` | All 1,128 tests pass |
| [jsoncpp](https://github.com/open-source-parsers/jsoncpp) `b4599d3` | All 5 `ctest` cases pass |
| [HiGHS](https://github.com/ERGO-Code/HiGHS) `ae2dc9e` | The same output apart from times for 109 of its own test instances, on one thread with at most 10 seconds each. Its unit tests were not run |

This only shows that they still work. There are no timings yet.

```sh
python3 tests/drop-in/run.py                             # Uses g++
CXX="g++-14 clang++" python3 tests/drop-in/run.py        # Or these, one after the other
```
