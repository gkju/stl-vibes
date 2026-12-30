# The tests of libstdc++ and libc++, run on our types

The two large open standard libraries come with thousands of tests that follow the text of the standard. `run.py` puts `vibes::map` where they say `std::map`, and so on for the other containers and all algorithms, and runs them.

```sh
python3 tests/standard/fetch.py                             # downloads the tests, once
python3 tests/standard/run.py libstdcxx --cxx g++           # C++23, on libstdc++
python3 tests/standard/run.py libcxx --cxx g++ --std 20
python3 tests/standard/run.py libcxx --cxx clang++ --host libc++
python3 tests/standard/run.py libcxx --filter 'map.*extract' --keep
```

A whole suite takes 10 to 25 minutes on four cores. With `--known`, only failures that [known.csv](known.csv) doesn't list count.

On GitHub, [standard.yml](../../.github/workflows/standard.yml) does this for every pull request that changes the headers, with GCC 15 and Clang 21 on libstdc++. A test that starts to fail has to be repaired, or needs a line in `known.csv` that says why the standard allows it.

## Results

With GCC 15.2 on libstdc++:

| Tests | C++ | Pass | Fail | Fail with `std` too | Skipped |
|---|---|---|---|---|---|
| libstdc++ 15.2 | 23 | 1086 | 37 | 2 | 599 |
| libstdc++ 15.2 | 20 | 1062 | 37 | 2 | 623 |
| libc++ 21.1 | 23 | 1017 | 35 | 40 | 79 |
| libc++ 21.1 | 20 | 992 | 35 | 39 | 105 |

- **Skipped** are tests for another version of C++, tests of the wording of error messages, of special modes such as `_GLIBCXX_DEBUG`, and tests that use none of our names. `--json FILE` writes the reason for each.
- **Fail with `std` too** are tests that also fail when nothing is replaced, for example because libstdc++ has not implemented something that libc++ tests. They say nothing about our types.

[known.csv](known.csv) gives a reason for each failure. Most count allocations or buckets in a way the standard doesn't ask for. A reason that starts with `DIFFERENT` is a real deviation from the standard.

## Our own tests here

Two things that the tracker asks for are hardly in those suites. [complexity.cpp](complexity.cpp) counts how often algorithms and containers call comparisons, predicates and hash functions, and [policies.cpp](policies.cpp) checks that an exception inside a parallel algorithm ends the program. They run with the other tests of the repository.

## What this does not show

- **The classic algorithms that we take over from `std` unchanged** are tested too, but then the tests check the host library.
- **Replacing names isn't always possible.** A test that calls `sort(a, b)` after `using namespace std` gets ours. One that finds it through the namespace of its arguments still gets that of `std`.

## Licences

The tests aren't part of this repository. Those of libstdc++ are under the GPL 3, those of libc++ under the Apache License 2.0 with LLVM exceptions. `fetch.py` downloads them from the source packages of Ubuntu and keeps the licence files next to them.
