# Containers and allocators apart

**On these programs our own allocators add almost nothing to our containers. The huge pages of glibc's own `malloc` add more than all of them, for 12 to 13% more memory.** Measured on 31 December 2026. All of these programs were picked because they use the STL a lot. In the eight of [new-programs.md](new-programs.md), which a rule picked, neither our containers nor our allocators change anything.

| | |
|---|---|
| Library | `main` at 0f9dd2f, plus the allocators of the branches `allocators` and `portable/zen5/local-allocator` |
| Compiler | GCC 15.2, `-O3 -march=x86-64-v3`, C++20 |
| PC | Ryzen 9 5950X (Zen 3), Ubuntu 26.04 in WSL2, glibc 2.43, one core, transparent huge pages on `madvise` |
| Timing | `allocators.py run`: five rounds, all versions once in each round, in random order, one program at a time. A run is repeated if other programs keep more than three processors busy |
| Numbers | Median of the five ratios to `std` in the same round, then the geometric mean over a program's inputs, then over the programs |
| Outputs | All the same as with `std`, for every version with another allocator (`repeat.sh check`) |

- **std again** is `std` timed against itself, so it shows the noise.
- **pool**, **huge** and **local** are `pool_allocator`, `huge_allocator` and `local_allocator` for all sets and maps that the program names without an allocator. `local` runs on the containers of `main`, without the changes to containers on its own branch.
- **glibc huge pages** is `GLIBC_TUNABLES=glibc.malloc.hugetlb=1`, an environment variable. **jemalloc** and **mimalloc** (3.2.8) are loaded with `LD_PRELOAD`. All three serve every allocation of the program, not only those of the containers.

| | SymEngine | OpenFst | bedtools | HiGHS | Mean | Mean without `large-int-bounds.lp` | Peak memory |
| --- | --: | --: | --: | --: | --: | --: | --: |
| std again | 1.00x | 1.00x | 1.00x | 1.00x | 1.001x | 1.001x | 1.00 |
| std, pool | 1.14x | 1.01x | 1.00x | 1.02x | 1.042x | 1.038x | 1.00 |
| std, huge | 1.02x | 1.01x | 1.01x | 1.00x | 1.010x | 1.010x | 1.01 |
| std, local | 1.07x | 1.01x | 1.01x | 1.02x | 1.028x | 1.023x | 1.00 |
| std, glibc huge pages | 1.13x | 1.20x | 1.19x | 1.02x | 1.132x | 1.132x | 1.12 |
| std, jemalloc | 1.09x | 1.04x | 1.01x | 1.03x | 1.042x | 1.038x | 1.04 |
| std, mimalloc | 1.06x | 1.11x | 1.03x | 1.03x | 1.058x | 1.054x | 1.04 |
| ours | 1.21x | 1.07x | 1.01x | 1.14x | 1.106x | 1.076x | 1.03 |
| ours, pool | 1.24x | 1.08x | 1.00x | 1.14x | 1.112x | 1.081x | 1.03 |
| ours, huge | 1.18x | 1.07x | 1.00x | 1.14x | 1.096x | 1.067x | 1.04 |
| ours, local | 1.21x | 1.07x | 1.01x | 1.13x | 1.104x | 1.075x | 1.04 |
| ours, glibc huge pages | 1.36x | 1.30x | 1.20x | 1.15x | 1.249x | 1.215x | 1.13 |
| ours, jemalloc | 1.27x | 1.10x | 1.01x | 1.15x | 1.130x | 1.099x | 1.07 |
| ours, mimalloc | 1.26x | 1.16x | 1.03x | 1.15x | 1.148x | 1.117x | 1.09 |

Peak memory is relative to `std`. A program starts at about 7.5 MB with this way of measuring, so small ones look more alike than they are.

`large-int-bounds.lp` is a special case: 25 variables, and one loop over a `std::multimap`. Published for the same four programs, on a Zen 5: 1.25x, 1.09x, 1.01x and 1.14x, so 1.12x on average, and HiGHS 1.02x without that file. These programs were chosen because they use the STL a lot, and the library was tuned on them. So they say how much of a gain is the allocator's, not what other software gains.

## fastBPE

Three rounds, 40,000 codes from the first 100 MB of Wikipedia, and then their use on the same text. Published, on a Zen 5: 1.46x for both together.

| | learnbpe | applybpe | Mean | Peak memory |
| --- | --: | --: | --: | --: |
| std again | 1.00x | 1.01x | 1.00x | 1.00, 1.00 |
| std, pool | 1.17x | 1.11x | 1.14x | 0.92, 0.98 |
| std, glibc huge pages | 1.17x | 1.16x | 1.17x | 1.00, 1.00 |
| std, mimalloc | 1.09x | 1.09x | 1.09x | 0.90, 0.98 |
| ours | 1.48x | 1.38x | 1.43x | 0.86, 0.97 |
| ours, pool | 1.52x | 1.36x | 1.44x | 0.94, 0.97 |
| ours, local | 1.51x | 1.45x | 1.48x | 0.95, 0.98 |
| ours, glibc huge pages | 1.65x | 1.57x | 1.61x | 0.86, 0.97 |
| ours, mimalloc | 1.43x | 1.38x | 1.40x | 0.96, 0.99 |

The output of `applybpe` is the same for every version. Peak memory is `learnbpe`'s and `applybpe`'s, relative to `std`.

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

Relative to `std`, geometric mean over the 19 inputs, one run each with `perf`, only what the program does itself:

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

| | std again | std, pool | std, local | std, glibc huge pages | ours | ours, pool | ours, huge | ours, local | ours, mimalloc | ours, glibc huge pages |
| --- | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: |
| bedtools closest | 1.01 | 1.02 | 1.01 | 1.09 | 1.03 | 1.01 | 1.02 | 1.01 | 1.04 | 1.10 |
| bedtools cluster | 1.00 | 0.95 | 0.99 | 1.00 | 1.00 | 0.97 | 0.98 | 0.98 | 0.99 | 1.00 |
| bedtools intersect | 1.00 | 1.02 | 1.02 | 1.43 | 1.01 | 1.01 | 1.00 | 1.02 | 1.03 | 1.44 |
| bedtools jaccard | 1.00 | 1.02 | 0.99 | 1.20 | 1.02 | 1.01 | 0.99 | 1.01 | 1.03 | 1.24 |
| bedtools merge | 0.99 | 1.02 | 1.04 | 1.00 | 0.99 | 1.00 | 0.99 | 1.04 | 1.00 | 0.99 |
| bedtools sort | 1.00 | 1.00 | 1.00 | 1.52 | 1.00 | 1.00 | 1.01 | 1.00 | 1.10 | 1.53 |
| HiGHS bell5.mps | 1.00 | 1.01 | 1.01 | 1.01 | 1.09 | 1.09 | 1.09 | 1.08 | 1.11 | 1.10 |
| HiGHS dcmulti.mps | 1.00 | 1.01 | 1.00 | 1.01 | 1.00 | 1.00 | 1.00 | 1.00 | 1.01 | 1.01 |
| HiGHS gesa2.mps | 1.00 | 1.00 | 1.00 | 1.03 | 0.99 | 1.00 | 1.00 | 0.99 | 0.99 | 1.02 |
| HiGHS issue-3451.mps | 1.00 | 1.00 | 1.00 | 1.02 | 1.01 | 1.00 | 1.01 | 1.00 | 1.00 | 0.97 |
| HiGHS large-int-bounds.lp | 1.00 | 1.10 | 1.11 | 1.01 | 1.77 | 1.78 | 1.76 | 1.74 | 1.78 | 1.80 |
| OpenFst compose | 1.01 | 0.98 | 1.00 | 1.21 | 1.11 | 1.13 | 1.11 | 1.11 | 1.19 | 1.39 |
| OpenFst determinise | 1.00 | 1.02 | 1.02 | 1.22 | 1.06 | 1.07 | 1.06 | 1.05 | 1.14 | 1.26 |
| OpenFst minimise | 1.00 | 1.03 | 1.01 | 1.18 | 1.04 | 1.05 | 1.05 | 1.05 | 1.15 | 1.24 |
| SymEngine expand2 | 0.99 | 1.12 | 1.10 | 1.08 | 1.06 | 1.02 | 1.10 | 1.09 | 1.00 | 1.18 |
| SymEngine expand6 | 1.01 | 1.18 | 1.08 | 1.18 | 1.33 | 1.34 | 1.28 | 1.25 | 1.44 | 1.56 |
| SymEngine expand7 | 0.99 | 1.07 | 1.00 | 1.01 | 0.99 | 0.97 | 0.98 | 0.97 | 0.98 | 1.00 |
| SymEngine series | 0.99 | 1.03 | 1.01 | 1.01 | 1.40 | 1.33 | 1.28 | 1.23 | 1.37 | 1.38 |
| SymEngine symbench | 1.01 | 1.29 | 1.18 | 1.41 | 1.33 | 1.67 | 1.31 | 1.62 | 1.65 | 1.87 |

A single run of HiGHS on `issue-3451.mps` with ours and glibc's huge pages took 1.74 s instead of 1.31 s, all of it in the kernel. The other four didn't.
