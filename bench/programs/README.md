# The 11 projects: what the 1.11x rests on, and how to repeat it

**Result:** with stl-vibes in place of `std`, 11 open-source C++ projects run 1.11 times as fast on average (1.1119), without PGO. The median project gains 1.05x.

## What it rests on

| | |
|---|---|
| Library | stl-vibes at commit 61e7db0, only the types that keep the guarantees of `std` |
| Baseline | libstdc++ of GCC 15.2.0, same flags: `-O3 -march=znver5`, C++20 |
| PC | Ryzen 9 9950X3D, one core of the group with 32 MB of L3, Ubuntu 26.04 in WSL2, boost on, clock not fixed |
| Timing | 30 December 2026, one program at a time, `std` and ours back to back in random order |
| Rounds | 5 to 31 for each of the 49 inputs, planned beforehand. Some rounds were lost to disturbances or the time limit, none was dropped for its result |
| Code layout | Median over up to five link orders, except for fastBPE, Clipper2 and OpenFst, which have one |
| Average | Geometric mean over a project's inputs, then over the projects |
| Outputs | The same as with `std` for every project, except fastBPE's `learnbpe` (below) |

| Project | Speedup | | Project | Speedup |
|---|--:|---|---|--:|
| fastBPE | 1.456 | | Gmsh | 1.034 |
| SymEngine | 1.252 | | Cppcheck | 1.032 |
| Assimp | 1.214 | | GEOS | 1.024 |
| HiGHS | 1.142 | | bedtools | 1.011 |
| OpenFst | 1.093 | | Clipper2 | 1.000 |
| Draco | 1.053 | | | |

**Spread:** half of the inputs vary by more than 6% between their lowest and highest round, the worst by 22.5%. The medians are steadier: resampling the rounds moves the average only between 1.110 and 1.115.

## Exceptions

- **In the 1.11x without PGO: none for Assimp or OpenFst.** Assimp's added `reserve(64)` and OpenFst's two changed `throw` statements belong to an older run, at commit ff42d03. The library was fixed afterwards and both were removed.
- **The PGO average of 1.11x in the README's picture is from that older run**, so it does contain both. The same comparison at 61e7db0 gives 1.118, with fewer rounds and without fastBPE's `learnbpe`.
- **Gmsh** keeps `std`'s hash tables and is built with `-ffp-contract=off` on both sides, because its mesh depends on them.
- **`std::multimap` stays `std`'s** in Assimp, bedtools, Cppcheck, Gmsh, OpenFst and SymEngine, whose copies were made before the library had one. HiGHS has ours.
- **fastBPE's `learnbpe` does slightly different work.** It breaks ties in the order of its hash tables, so with ours some of its 40,000 pairs come in another order, and 35 of them differ. With a fixed order in both, the results are the same.
- Most projects needed small source edits, such as C++20 or the names of hot types. `rename.py` does the renaming, and `patches/` has every other change.

## How far to trust it

- **Not a random sample.** We looked for programs that spend time in STL containers and sorts. Typical software gains less.
- **A few projects carry it.** Without fastBPE, SymEngine and Assimp the average is 1.05x. Drawing 11 projects again from these 11 gives anything from 1.05x to 1.19x.
- **One input stands out.** HiGHS gains 1.80x on `large-int-bounds`, a tiny problem with one loop over a `multimap`. Without it HiGHS is at 1.02x and the average at 1.10x.
- **A few percent on one input may be code layout.** Linking the same files in another order moved some times by up to 7%. The largest loss is SymEngine's `expand7`, at 0.96x.
- **One CPU, one compiler, one standard library.** Nothing here was timed on Intel, and there are no finished results for these projects at x86-64-v3 or v2, with Clang, or with libc++.
- **PGO:** Gmsh's `PHX` gets slower with PGO, for `std` too (0.82x), because no training mesh uses the Netgen code it needs. `std` with PGO against plain `std` was only checked properly for a few inputs, so quote no average for it.

## Repeating it on another PC

```sh
sudo apt install g++-15 cmake ninja-build make git curl rsync python3 libgmp-dev zlib1g-dev liblzma-dev libbenchmark-dev
git clone https://github.com/gkju/stl-vibes && cd stl-vibes
git worktree add ../published 61e7db0
CXX=g++-15 CC=gcc-15 CPU=2 bench/programs/repeat.sh ~/repeat ../published/include
```

`repeat.sh` downloads the sources at fixed commits, renames the containers, applies the patches, builds both versions, compares their outputs and times them. The steps `fetch`, `build`, `inputs`, `check` and `time` can also be run one by one. The work folder takes about 6 GB.

**What was tested,** on the PC of the published run, on 30 December 2026:

- The downloads give exactly the sources that were timed.
- All builds worked from scratch, in 15 minutes with 26 compilers, and every compared output was the same as with `std`. `swap.hpp` and the patches were shortened after that. The patched sources are still exactly the same, but nothing has been built with the shorter `swap.hpp` yet.
- **The step `time` has never run to the end.** We only checked that every program and input it names exists. The published times come from another timer, which also checks that the PC is quiet and tries several link orders. It only works on that PC, so it isn't here.

**On an Intel laptop:**

- It builds with `-march=native`. **Many Intel laptops have no AVX-512**, and then the library uses its AVX2 code, which gains less. Check with `grep -c avx512vl /proc/cpuinfo`. Don't compare the result with 1.11x as if it were the same test.
- Set `CPU` to a performance core (`lscpu -e` shows the highest clocks), plug the laptop in and close everything else. The timer does not notice other programs or heat.
- Use more rounds (`ROUNDS=11`) if the ranges it prints are wide.

## Licences

Each file in `patches/` falls under the licence of the project that it changes, not under the licence of this repository. Gmsh's is the GPL, and that of GEOS the LGPL.
