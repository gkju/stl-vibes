# Existing software on stl-vibes

The shim lets C++11 and later code use the [library's algorithms](../README.md) after a recompile, without source changes. It puts its own `<algorithm>` and `<numeric>` in front of the standard ones. Those include the real header, then add overloads to `namespace std` for the calls below.

## Use it

For a CMake project that you do not want to edit:

```sh
cmake -S project -B build -DCMAKE_PROJECT_INCLUDE=/path/to/stl-vibes/shim/inject.cmake
```

For your own `CMakeLists.txt`:

```cmake
add_subdirectory(stl-vibes/shim)
target_link_libraries(app PRIVATE vibes::shim)
```

For any other build system, build this directory and pass the header directory and the archive:

```sh
cmake -S shim -B build-shim && cmake --build build-shim
g++ -isystem shim/include app.cpp build-shim/libvibes_shim.a
```

One binary can run both ways:

| Environment | Effect |
| --- | --- |
| `VIBES_SHIM=off` | Every call goes to the standard library. |
| `VIBES_SHIM=stats` | Prints how many calls reached our code, for each program and shared library that contains the shim. |

`-DVIBES_SHIM_DISABLE` turns it off for one source file.

## What it replaces

Ranges have to be pointers or the iterators of `vector`, `string`, `span` or `array`.

| Call | Elements | From |
| --- | --- | ---: |
| `sort`, also with `std::less` or `std::greater`, also on reverse iterators | 16- to 64-bit integers, `float`, `double` | 96 |
| `stable_sort`, with the same orders | 16- to 64-bit integers | 96 |
| `find` | 16- to 64-bit integers | 96 |
| `mismatch`, `adjacent_find`, `unique`, `unique_copy` | 8- to 64-bit integers | 96 |
| `count`, `min_element`, `max_element`, `minmax_element`, `remove`, `remove_copy`, `replace` | 8- to 64-bit integers | 64 |
| `accumulate` into an integer, also with `std::plus` | 8- to 64-bit integers | 128 |

Everything else resolves to the standard templates exactly as before: other containers and element types, shorter ranges, lambdas and other predicates, `std::ranges`, execution policies and constant evaluation. So do calls inside libstdc++ and inside libraries that are not recompiled.

- **The program keeps its own flags and language version.** The kernels are a separate archive built with AVX-512, so no `-march` reaches the rest of the program.
- **The CPU is checked at start-up.** Without AVX-512 and VBMI2 every call goes to the standard library.
- **Results are the same** with two exceptions. `sort` may order `-0.0` and `0.0` differently, which the standard allows. A range with NaN goes to `std::sort`.
- **With a sanitizer, another standard library or another architecture** the headers add nothing.

Adding overloads to `namespace std` is undefined behaviour by the letter of the standard. It works because GCC and Clang prefer the more specialised template. Tested with GCC 15.2 and Clang 21.1 on libstdc++ 15.

`inject.cmake` starts working at the first `project()` call that enables C++. It misses C++ enabled only by `enable_language`, and it does not follow into `ExternalProject` builds.

## Existing projects

Each was built twice from unmodified sources with GCC 15.2.0 and `inject.cmake`, once with the shim and once without. Both builds gave the same results in every project's own tests.

| Project | Tests | Calls that reached a kernel during the tests |
| --- | --- | --- |
| [HiGHS](https://github.com/ERGO-Code/HiGHS) `ae2dc9e` | 543 unit tests and 198 other `ctest` cases pass | `sort`, `find`, `count`, `remove` |
| [NetworKit](https://github.com/networkit/networkit) `bbb498b` | 3,984 pass | `sort`, `max_element`, `find`, `unique`, `min_element`, `accumulate` |
| [Abseil](https://github.com/abseil/abseil-cpp) `c8713ec` | 358 pass, 1 does not compile in either build with the GoogleTest used | `sort` |
| [OpenCV](https://github.com/opencv/opencv) `16f4c7a`, core module | 19,134 pass, the same 7 fail in both | None, the inputs are too short |

For OpenCV a separate check sorted matrices of seven element types and five sizes, up to 5,000 rows, in every direction. Both builds gave identical output.

**Gains depend on how much time a program spends in these calls.** Ryzen 9 9950X3D, WSL2, one pinned CPU:

- **OpenCV's own `cv::sort` benchmark**, built without IPP: 14–18× faster for 16- and 32-bit elements and 10× for `double`. The 8-bit sort is not replaced. It ran 3–7% slower, also with `VIBES_SHIM=off`. Its instructions are the same, so the likely cause is where the linker placed them.
- **HiGHS** solving seven of its test instances: no change, 0.97–1.01×.

## Short inputs

These timings and the ones above are from December 2026, with an earlier version of the kernels. [bench/shim.cpp](../bench/shim.cpp) compares each kernel with the standard template in programs built with plain `-O2` and `-O3`. [Every case](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/9950x3d-shim.csv) is recorded for two rounds. Other single-threaded work may have run on other CPUs. From the minimum sizes up, 2,159 of 2,368 cases are over 5% faster in both rounds and 88 are over 5% slower:

- **`find` with a hit in the first 21 elements** costs up to 2.5 ns more.
- **`sort` on ordered 64-bit keys**, mostly 96 to 512 of them, drops to 0.59× at worst. This comes from the [baseline sort](../bench/sort/README.md), which has changed since.

## Tests

`ctest` compares every replaced call with the standard template in C++11, 14, 17, 20 and 23, checks that other calls do not reach a kernel, and builds [a small untouched project](tests/project) through `inject.cmake`.
