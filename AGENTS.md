# For agents and new maintainers

stl-vibes is a header-only C++20 library: `vibes::set`, `map`, `unordered_*`, `sort` and algorithms that replace those of `std` and should be faster. **Read [HANDOVER.md](HANDOVER.md) first.** It has the goal, the next tasks in order and the map of the repository. [ROADMAP.md](ROADMAP.md) has the long-term plan.

## Build and test

Nothing to build for the library itself. Each folder in `tests` is a CMake project:

```sh
cmake -S tests/ordered -B build/ordered -G Ninja -DCMAKE_BUILD_TYPE=Release -DVIBES_ARCH=x86-64-v3
cmake --build build/ordered && ctest --test-dir build/ordered -j8 --output-on-failure
```

- `VIBES_ARCH` is `native`, `x86-64-v2`, `x86-64-v3` (AVX2) or `x86-64-v4` (AVX-512). `-DVIBES_SANITIZE=ON` adds the sanitizers. Use Clang for those: GCC 13 to 15.2 compiles AVX-512 masks wrongly together with the undefined behaviour sanitizer.
- `ordered` is by far the largest. Build one program with `--target` while you work.
- Changed a container: also run `tests/standard/run.py`, std's own tests with our names in them. It has found what ours missed. The workflow `Standard` does it on GitHub for every pull request that changes the headers. libstdc++'s tests are GPL, so they are downloaded and never committed.
- Changed `wiki/*.md`: run `python3 wiki/build.py` (needs `markdown-it-py==3.0.0`). Changed `conformance/status.csv`: run `python3 conformance/render.py`. CI checks both.
- A pull request runs GCC 15 and Clang 21, with and without AVX-512 and sanitizers, and other platforms.

## Rules

- **Right first.** The types without `fast` in their name follow the standard, including what elements, comparators and allocators may do.
- **No slower than `std`,** for any operation or size. A loss to `std` comes before a loss to our own older version. Small trades that improve the whole are fine, large regressions are not.
- **Report losses.** Don't tune to a benchmark, and don't quote a number without machine, compiler, inputs and what limits it. [handover/results.md](handover/results.md) lists the traps that have already cost us wrong results. Read it before you time anything.
- **Defaults must work on an ordinary Linux:** no special kernel settings, no root, not much more memory.
- **What shows no gain doesn't go in.**
- Commit the code and the summary of a measurement, never raw recordings.
- The repository is public. No personal data, local paths, machine names or chat logs in files, branches, commits or pull requests. Don't copy code under the GPL or without a licence.
