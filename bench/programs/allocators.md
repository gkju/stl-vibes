# Containers and allocators apart

**Our allocators add nothing to our containers: on the 11 published programs ours is 1.098x as fast as `std`, and 1.098x with `pool_allocator`. The huge pages of glibc's own `malloc` bring ours to 1.242x, and `std` to 1.133x, for 6% more memory.** Measured on 31 December 2026 and 1 January 2027 on another processor than the published numbers, which give ours 1.11x. All of these programs were picked because they use the STL a lot, and the library was tuned on them. In the eight of [new-programs.md](new-programs.md), which a rule picked, neither our containers nor our allocators change anything. [mold.md](mold.md) has one more program.

| | |
|---|---|
| Library | `main` at 0f9dd2f, plus the allocators of the branches `allocators` and `portable/zen5/local-allocator` |
| Compiler | GCC 15.2, `-O3 -march=x86-64-v3`, C++20 |
| PC | Ryzen 9 5950X (Zen 3), Ubuntu 26.04 in WSL2, glibc 2.43, one core, transparent huge pages on `madvise` |
| Timing | `allocators.py run`: five rounds, three for fastBPE, all versions once in each round, in random order, one program at a time. A run is repeated if other programs keep more than three processors busy |
| Numbers | Median of the ratios to `std` in the same round, then the geometric mean over a program's inputs, then over the programs |
| Outputs | The same as with `std`, for every version with another allocator (`repeat.sh check`). `learnbpe` isn't compared, since it breaks ties in the order of its hash table. SymEngine and GEOS are compared with a small program each instead of their benchmarks |

- **std again** is `std` timed against itself, so it shows the noise.
- **pool**, **huge** and **local** are `pool_allocator`, `huge_allocator` and `local_allocator` for all sets and maps that the program names without an allocator. `local` runs on the containers of `main`, without the changes to containers on its own branch.
- **glibc huge pages** is `GLIBC_TUNABLES=glibc.malloc.hugetlb=1`, an environment variable. **jemalloc** and **mimalloc** (3.2.8) are loaded with `LD_PRELOAD`. All three serve every allocation of the program, not only those of the containers.

| | Mean of 11 | Mean of 9 | Peak memory |
| --- | --: | --: | --: |
| std again | 1.001x | 1.001x | 1.00 |
| std, pool | 1.036x | 1.027x | 1.04 |
| std, huge |  | 1.004x | 1.00 |
| std, local |  | 1.017x | 1.00 |
| std, glibc huge pages | 1.133x | 1.139x | 1.06 |
| std, jemalloc |  | 1.055x | 1.05 |
| std, mimalloc | 1.079x | 1.085x | 1.10 |
| ours | 1.098x | 1.076x | 1.01 |
| ours, pool | 1.098x | 1.076x | 1.01 |
| ours, huge |  | 1.067x | 1.02 |
| ours, local |  | 1.073x | 1.03 |
| ours, glibc huge pages | 1.242x | 1.229x | 1.07 |
| ours, jemalloc |  | 1.110x | 1.08 |
| ours, mimalloc | 1.163x | 1.156x | 1.13 |

The mean of 9 leaves out fastBPE and Gmsh, which weren't built with every allocator or timed with jemalloc. Peak memory is the mean of those 9, relative to `std`. A program starts at about 7.5 MB with this way of measuring, so small ones look more alike than they are.

## Each program

"Published" is ours on a Zen 5, from [bench/README.md](../README.md).

| | Published | ours | std, pool | std, glibc huge pages | std, mimalloc | ours, pool | ours, glibc huge pages | ours, mimalloc |
| --- | --: | --: | --: | --: | --: | --: | --: | --: |
| fastBPE | 1.46x | 1.43x | 1.14x | 1.17x | 1.09x | 1.44x | 1.61x | 1.40x |
| SymEngine | 1.25x | 1.21x | 1.14x | 1.13x | 1.06x | 1.24x | 1.36x | 1.26x |
| Assimp | 1.21x | 1.14x | 1.01x | 1.25x | 1.05x | 1.14x | 1.42x | 1.21x |
| HiGHS | 1.14x | 1.14x | 1.02x | 1.02x | 1.03x | 1.14x | 1.15x | 1.15x |
| OpenFst | 1.09x | 1.07x | 1.01x | 1.20x | 1.11x | 1.08x | 1.30x | 1.16x |
| Draco | 1.05x | 1.06x | 1.03x | 1.36x | 1.11x | 1.05x | 1.46x | 1.17x |
| Cppcheck | 1.03x | 1.03x | 1.02x | 1.08x | 1.17x | 1.01x | 1.13x | 1.19x |
| Gmsh | 1.03x | 1.01x | 1.02x | 1.05x | 1.02x | 1.01x | 1.06x | 1.02x |
| GEOS | 1.02x | 1.04x | 1.02x | 1.05x | 1.14x | 1.05x | 1.09x | 1.19x |
| bedtools | 1.01x | 1.01x | 1.00x | 1.19x | 1.03x | 1.00x | 1.20x | 1.03x |
| Clipper2 | 1.00x | 1.00x | 1.00x | 1.02x | 1.06x | 1.00x | 1.02x | 1.06x |

- **Losses with our containers and the usual allocator:** Gmsh `lam3d_shell2_indxz` 0.96x, GEOS `grid intersection` 0.98x. All other inputs are within 1% of `std` or faster.
- **`pool_allocator` helps `std`** in SymEngine and fastBPE, and makes its mean 1.036x. With our containers little of that is left, probably because they allocate less often.
- **jemalloc** makes Cppcheck 1.28x as fast with `std`, and Assimp's `OBJ to GLB` 0.87x. **mimalloc** helps most programs a little and takes 10% more memory. Its largest loss with `std` is 0.95x, in SymEngine's `series`.
- `large-int-bounds.lp` of HiGHS is a special case: 25 variables, and one loop over a `std::multimap`. Without it ours is at 1.088x, and 1.229x with glibc's huge pages.

## Why glibc's huge pages help

They save page faults. Sums of the medians over the inputs of a program, in seconds:

| | Time | In the program | In the kernel | Page faults |
|---|--:|--:|--:|--:|
| SymEngine, std | 1.71 | 1.38 | 0.35 | 103,965 |
| SymEngine, std, glibc huge pages | 1.33 | 1.22 | 0.09 | 4,153 |
| SymEngine, ours | 1.36 | 1.00 | 0.35 | 108,663 |
| SymEngine, ours, pool | 1.21 | 0.92 | 0.27 | 68,181 |
| SymEngine, ours, huge | 1.37 | 1.01 | 0.35 | 104,931 |
| SymEngine, ours, glibc huge pages | 1.05 | 0.92 | 0.12 | 4,107 |
| OpenFst, std | 2.68 | 2.12 | 0.56 | 160,627 |
| OpenFst, std, glibc huge pages | 2.22 | 1.96 | 0.26 | 13,325 |
| OpenFst, ours | 2.53 | 2.01 | 0.53 | 159,323 |
| OpenFst, ours, glibc huge pages | 2.07 | 1.84 | 0.23 | 13,122 |

- About two thirds of what they save is time in the kernel. Page faults cost more in a virtual machine such as WSL2, so the gain may be smaller on Linux without one. That wasn't measured.
- `huge_allocator` leaves the number of page faults as it was. It only serves the containers, and most memory of these programs is probably elsewhere.

## Memory reads

Relative to `std`, geometric mean over the 19 inputs of bedtools, HiGHS, OpenFst and SymEngine, one run each with `perf`, only what the program does itself:

| | Cycles | Instructions | Cache lines read from memory | Misses of the L2 | Misses of the L2 TLB |
|---|--:|--:|--:|--:|--:|
| std, pool | 0.96 | 0.96 | 0.97 | 0.95 | 0.92 |
| std, huge | 0.99 | 1.00 | 0.97 | 0.97 | 0.95 |
| std, local | 0.97 | 0.98 | 0.96 | 0.94 | 0.91 |
| ours | 0.89 | 0.98 | 0.90 | 0.83 | 0.82 |
| ours, pool | 0.90 | 0.98 | 0.90 | 0.82 | 0.83 |
| ours, huge | 0.90 | 0.99 | 0.89 | 0.82 | 0.78 |
| ours, local | 0.89 | 0.98 | 0.93 | 0.80 | 1.01 |
| std, glibc huge pages | 0.96 | 1.00 | 0.89 | 0.83 | 0.48 |
| std, jemalloc | 0.96 | 0.94 | 1.01 | 0.95 | 0.92 |
| std, mimalloc | 0.95 | 0.92 | 1.03 | 1.01 | 1.09 |
| ours, glibc huge pages | 0.86 | 0.98 | 0.96 | 0.73 | 0.40 |
| ours, jemalloc | 0.87 | 0.93 | 1.01 | 0.81 | 0.86 |
| ours, mimalloc | 0.86 | 0.91 | 0.92 | 0.88 | 1.05 |

- Our containers read 10% fewer cache lines from memory, and none of our allocators lowers that by more than another 1%. This number moves a lot from input to input for programs that fit into the cache.
- For reads and writes of a known size the counters were right to within 20%, mostly 5%. What is written back to memory can't be counted in WSL2, which doesn't pass on the counters of the memory controller.

## Every input

Speed relative to `std`. An empty field wasn't built or timed.

| | std, seconds | std again | std, pool | std, huge | std, local | std, glibc huge pages | std, jemalloc | std, mimalloc | ours | ours, pool | ours, huge | ours, local | ours, glibc huge pages | ours, jemalloc | ours, mimalloc |
| --- | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: |
| Assimp OBJ to GLB | 1.44 | 1.00 | 0.96 | 1.01 | 0.97 | 1.30 | 0.87 | 1.04 | 1.14 | 1.12 | 1.07 | 1.08 | 1.47 | 0.93 | 1.22 |
| Assimp PLY to OBJ | 3.66 | 1.01 | 1.06 | 1.00 | 1.05 | 1.19 | 1.00 | 1.06 | 1.14 | 1.15 | 1.15 | 1.14 | 1.37 | 1.10 | 1.20 |
| bedtools closest | 0.04 | 1.01 | 1.02 | 1.00 | 1.01 | 1.09 | 1.03 | 1.03 | 1.03 | 1.01 | 1.02 | 1.01 | 1.10 | 1.04 | 1.04 |
| bedtools cluster | 0.05 | 1.00 | 0.95 | 0.98 | 0.99 | 1.00 | 1.00 | 0.98 | 1.00 | 0.97 | 0.98 | 0.98 | 1.00 | 0.99 | 0.99 |
| bedtools intersect | 0.06 | 1.00 | 1.02 | 1.02 | 1.02 | 1.43 | 1.01 | 1.03 | 1.01 | 1.01 | 1.00 | 1.02 | 1.44 | 1.02 | 1.03 |
| bedtools jaccard | 0.04 | 1.00 | 1.02 | 1.03 | 0.99 | 1.20 | 1.01 | 1.02 | 1.02 | 1.01 | 0.99 | 1.01 | 1.24 | 1.02 | 1.03 |
| bedtools merge | 0.03 | 0.99 | 1.02 | 1.02 | 1.04 | 1.00 | 1.02 | 1.01 | 0.99 | 1.00 | 0.99 | 1.04 | 0.99 | 1.01 | 1.00 |
| bedtools sort | 0.10 | 1.00 | 1.00 | 1.01 | 1.00 | 1.52 | 1.00 | 1.11 | 1.00 | 1.00 | 1.01 | 1.00 | 1.53 | 0.99 | 1.10 |
| Clipper2 complex polygons | 29.31 | 1.00 | 1.00 | 1.00 | 1.00 | 1.02 | 1.06 | 1.06 | 1.00 | 1.00 | 1.00 | 1.00 | 1.02 | 1.06 | 1.06 |
| Cppcheck every 8th file of its lib | 30.86 | 1.00 | 1.02 | 0.99 | 1.02 | 1.08 | 1.28 | 1.17 | 1.03 | 1.01 | 1.01 | 1.03 | 1.13 | 1.29 | 1.19 |
| Draco decode | 0.16 | 1.00 | 0.99 | 1.00 | 0.99 | 1.41 | 1.03 | 1.09 | 1.01 | 1.00 | 1.01 | 1.02 | 1.45 | 1.04 | 1.14 |
| Draco encode | 0.63 | 0.99 | 1.06 | 1.00 | 1.01 | 1.30 | 1.04 | 1.13 | 1.11 | 1.11 | 1.12 | 1.09 | 1.48 | 1.09 | 1.20 |
| fastBPE applybpe | 24.85 | 1.01 | 1.11 |  |  | 1.16 |  | 1.09 | 1.38 | 1.36 |  | 1.45 | 1.57 |  | 1.38 |
| fastBPE learnbpe | 78.98 | 1.00 | 1.17 |  |  | 1.17 |  | 1.09 | 1.48 | 1.52 |  | 1.51 | 1.65 |  | 1.43 |
| GEOS Voronoi | 0.24 | 1.02 | 1.02 | 1.01 | 1.00 | 1.10 | 0.94 | 1.06 | 1.04 | 1.04 | 1.03 | 1.06 | 1.15 | 0.93 | 1.08 |
| GEOS coverage union | 0.15 | 1.01 | 1.02 | 1.00 | 0.98 | 1.10 | 1.15 | 1.20 | 1.00 | 1.01 | 1.04 | 1.03 | 1.10 | 1.15 | 1.30 |
| GEOS grid intersection | 0.03 | 1.00 | 0.99 | 0.99 | 1.00 | 1.00 | 0.97 | 1.15 | 0.98 | 1.00 | 1.00 | 1.00 | 0.99 | 0.97 | 1.12 |
| GEOS iterated buffer | 0.90 | 1.00 | 1.05 | 1.01 | 1.08 | 1.00 | 1.13 | 1.18 | 1.14 | 1.14 | 1.14 | 1.14 | 1.15 | 1.25 | 1.28 |
| Gmsh CoilAboveACrack | 1.81 | 1.00 | 1.01 |  |  | 1.00 | 1.00 | 0.99 | 1.00 | 1.00 |  |  | 1.00 | 1.00 | 1.00 |
| Gmsh PHX | 1.48 | 1.00 | 1.00 |  |  | 1.00 | 1.01 | 1.00 | 1.00 | 1.00 |  |  | 1.01 | 1.01 | 1.00 |
| Gmsh eddyblade3d-1 | 0.90 | 0.99 | 1.04 |  |  | 1.10 | 1.00 | 1.04 | 1.07 | 1.06 |  |  | 1.16 | 1.06 | 1.08 |
| Gmsh lam3d_shell2_indxz | 0.96 | 1.00 | 1.01 |  |  | 1.02 | 1.01 | 1.01 | 0.96 | 0.97 |  |  | 0.98 | 0.97 | 0.96 |
| Gmsh vulp5 | 1.61 | 1.01 | 1.03 |  |  | 1.10 | 1.00 | 1.04 | 1.05 | 1.02 |  |  | 1.16 | 1.02 | 1.06 |
| HiGHS bell5.mps | 0.32 | 1.00 | 1.01 | 1.01 | 1.01 | 1.01 | 1.04 | 1.03 | 1.09 | 1.09 | 1.09 | 1.08 | 1.10 | 1.12 | 1.11 |
| HiGHS dcmulti.mps | 0.94 | 1.00 | 1.01 | 1.00 | 1.00 | 1.01 | 1.01 | 1.02 | 1.00 | 1.00 | 1.00 | 1.00 | 1.01 | 1.01 | 1.01 |
| HiGHS gesa2.mps | 0.54 | 1.00 | 1.00 | 1.00 | 1.00 | 1.03 | 1.01 | 1.00 | 0.99 | 1.00 | 1.00 | 0.99 | 1.02 | 1.00 | 0.99 |
| HiGHS issue-3451.mps | 1.32 | 1.00 | 1.00 | 1.01 | 1.00 | 1.02 | 1.01 | 1.00 | 1.01 | 1.00 | 1.01 | 1.00 | 0.97 | 1.00 | 1.00 |
| HiGHS large-int-bounds.lp | 0.30 | 1.00 | 1.10 | 1.01 | 1.11 | 1.01 | 1.10 | 1.10 | 1.77 | 1.78 | 1.76 | 1.74 | 1.80 | 1.79 | 1.78 |
| OpenFst compose | 0.74 | 1.01 | 0.98 | 1.02 | 1.00 | 1.21 | 1.04 | 1.09 | 1.11 | 1.13 | 1.11 | 1.11 | 1.39 | 1.16 | 1.19 |
| OpenFst determinise | 0.92 | 1.00 | 1.02 | 1.01 | 1.02 | 1.22 | 1.05 | 1.12 | 1.06 | 1.07 | 1.06 | 1.05 | 1.26 | 1.10 | 1.14 |
| OpenFst minimise | 1.02 | 1.00 | 1.03 | 1.00 | 1.01 | 1.18 | 1.03 | 1.13 | 1.04 | 1.05 | 1.05 | 1.05 | 1.24 | 1.05 | 1.15 |
| SymEngine expand2 | 0.32 | 0.99 | 1.12 | 1.07 | 1.10 | 1.08 | 1.08 | 0.99 | 1.06 | 1.02 | 1.10 | 1.09 | 1.18 | 1.08 | 1.00 |
| SymEngine expand6 | 0.02 | 1.01 | 1.18 | 1.02 | 1.08 | 1.18 | 1.16 | 1.15 | 1.33 | 1.34 | 1.28 | 1.25 | 1.56 | 1.40 | 1.44 |
| SymEngine expand7 | 0.04 | 0.99 | 1.07 | 1.00 | 1.00 | 1.01 | 1.02 | 0.99 | 0.99 | 0.97 | 0.98 | 0.97 | 1.00 | 1.00 | 0.98 |
| SymEngine series | 0.11 | 0.99 | 1.03 | 0.98 | 1.01 | 1.01 | 0.98 | 0.95 | 1.40 | 1.33 | 1.28 | 1.23 | 1.38 | 1.45 | 1.37 |
| SymEngine symbench | 1.22 | 1.01 | 1.29 | 1.02 | 1.18 | 1.41 | 1.21 | 1.28 | 1.33 | 1.67 | 1.31 | 1.62 | 1.87 | 1.53 | 1.65 |

A single run of HiGHS on `issue-3451.mps` with ours and glibc's huge pages took 1.74 s instead of 1.31 s, all of it in the kernel. The other four didn't.
