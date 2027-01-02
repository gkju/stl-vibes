# What to tune: hot STL parts across projects

**In short:** containers of numbers and hash tables that are built and thrown away already gain a lot. What projects still spend time on, and we hardly change, is **sorting records with an own order**, **small ordered maps**, and **finding strings, pairs and pointers in hash tables**. Of the 19 established projects that a rule picked and we profiled, five were switched and timed, and none has a confirmed gain.

The projects below were all profiled, so all of them may be tuned on. Whoever does that needs new ones for the next honest average.

## The 11 published projects

Share of the whole run time in each group, in percent, with `std` → with ours. Mean over each project's inputs. Zen 5, GCC 15.2, `-O3 -march=znver5`, library 61e7db0. From `perf` samples, 5,000 to 24,000 per run, one run for each input and version, so differences of about one point mean nothing. "Find" includes hashing and comparing, "insert" allocating.

| Project | Hash: find | Hash: insert | Hash: copy, destroy | Ordered: find | Ordered: insert | Ordered: walk | Ordered: copy, destroy | Sort | All |
| --- | --: | --: | --: | --: | --: | --: | --: | --: | --: |
| SymEngine | 13 → 11 | 7 → 3 | 12 → 6 | 3 → 5 | 5 → 6 | 1 → 0 | 7 → 8 | 0 | 49 → 39 |
| fastBPE | 27 → 26 | 17 → 9 | 8 → 1 | 0 | 0 | 0 | 0 | 0 | 52 → 36 |
| Assimp | 11 → 8 | 7 → 2 | 3 → 0 | 8 → 7 | 2 → 2 | 2 → 0 | 1 → 0 | **9 → 11** | 42 → 30 |
| GEOS | 3 → 3 | 3 → 3 | 3 → 2 | 1 → 2 | 7 → 6 | 1 → 0 | 2 → 1 | **15 → 16** | 35 → 32 |
| HiGHS | 0 | 0 | 0 | 0 | 1 → 1 | 15 → 6 | 0 | 0 | 17 → 8 |
| OpenFst | 0 | 10 → 5 | 2 → 0 | 0 | 1 → 1 | 0 | 0 | 0 | 15 → 10 |
| Clipper2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | **12 → 12** | 12 → 13 |
| Gmsh | 0 | 0 | 0 | 1 → 1 | 2 → 1 | 0 | 0 | **5 → 5** | 9 → 7 |
| Draco | 1 → 1 | 5 → 3 | 3 → 0 | 0 | 0 | 0 | 0 | 0 | 9 → 4 |
| Cppcheck | 3 → 2 | 1 → 1 | 0 | 2 → 2 | 2 → 2 | 0 | 2 → 2 | 0 | 9 → 8 |
| bedtools | 0 | 0 | 0 | 4 → 3 | 2 → 1 | 0 | 0 | **1 → 1** | 7 → 6 |

The shares after switching are of a shorter run. The same as time taken, ours over `std`, only where a group is at least 3% of an input:

| Group | Time, ours / `std` |
| --- | --- |
| Hash: insert | 0.19 to 0.50, GEOS 0.71 and 0.87 |
| Hash: copy, destroy | 0.00 to 0.40, GEOS 0.91 |
| Hash: find | fastBPE 0.65 and 0.69, Assimp 0.59 and 0.63, SymEngine 0.12 to 1.10, GEOS 1.01 |
| Ordered: walk | 0.03 to 0.27 |
| Ordered: insert | 0.18 to 0.61 in most, GEOS 0.74 and 0.94, SymEngine 0.60 to 1.18, bedtools intersect 0.89 |
| Ordered: find | 0.8 to 0.96, SymEngine 1.7 to 1.8 in `expand2` and `expand7` |
| Ordered: copy, destroy | 0.44 to 0.94, SymEngine 1.1 to 1.4 in `expand7` and `symbench` |
| **Sort** | **0.96 to 1.05.** Gmsh 0.36, 0.86 and 0.91 |

## Projects that were not published

Chosen by fixed rules, not by how much they would gain ([rules and scripts](https://github.com/gkju/stl-vibes/tree/blind-study/bench/blind)).

**Established software from solvers, geometry, build tools and science.** 22 were picked and 19 profiled. The study was ended early. PCL, Qbs and SFCGAL were never profiled. "STL" counts sets, maps, sorts, heaps and searches with all they call. `vector` and `string` don't count. The [full report](https://github.com/gkju/stl-vibes/blob/5808310a38a8f22a1dabf930e72b011d042234fc1054bc7967845c5bb9c783b1/bench/blind/FIELDS-REPORT.md) has the intervals, the hot calls and the commands. All profiles are beside it in `fields-hot.csv`.

Speed is `std`'s time over ours with the types that keep all guarantees, on Zen 5 / with `x86-64-v3`. "We change" is the STL time in calls that the switching tool replaced at 654f349. The speed column keeps the original measurements.

| Project | STL | We change | Where | Speed | To do |
| --- | --: | --: | --- | --- | --- |
| mold 2.40.4 | 33% | 0.1% | One `std::ranges::upper_bound` of a signed 64-bit key in unsigned 32-bit numbers | 1.01 / 1.00 | PR 122 made the call eligible. [Retested with AVX2 on Zen 3](results.md#avx2-bounds-in-mold). Check Zen 5 and AVX-512 |
| CVC4 1.8 | 30% | – | Hash tables 28%, in many places. `NodeManager::poolLookup` 4%, with pointers as keys | Isn't valid C++20 | Try cvc5 |
| BamTools 2.5.3 | 30% | 3% | One `std::stable_sort` of whole records, 27% | 0.99 / 0.99 | [Sorting records](#1-sorting-records) |
| Binaryen 120 | 26% | 26% | `IString::interned`, a hash set of texts: 9%, and 26% in one input. Maps from names and pointers | 1.08 to 1.12, 1.02 to 1.04 without one input | The `fast*` types (157 containers, build not finished) |
| Ceres 2.2.0 | 13% | 11% | `unordered_map::find` with 64-bit keys 3%, `std::map` from pointers 2%, `std::sort` 2.5% | 0.99 / 0.99, `fast*` types 1.00 / 0.98 | A larger problem file. It uses 40% of the memory bandwidth that one core gets, so part of its time is waiting |
| vcflib 1.0.12 | 13% | 13% | `map<string, map<string, …>>` in `Variant::parse`: 7.5%. 47 outer names, most of 35 letters, 5 short inner ones | 1.00 / **0.98** | [Small ordered maps](#2-small-ordered-maps) with text keys |
| GATB-Core 1.4.2 | 9.5% | ? | `std::sort` of pairs of 64-bit numbers with an own comparison, 8% | – | [Sorting records](#1-sorting-records) |
| SolveSpace 3.1 | 4.3% | ? | `lower_bound` over indices that compares what they point to, 3% | – | Keep the keys beside the indices |
| OpenSCAD 2021.01 | 4.1% | ? | `nth_element` in CGAL 0.8% | – | Nothing, too spread out |
| LFortran 0.60.0 | 4.1% | ? | Makes and destroys `std::map`s for each file, 1.2% | – | Cheap construction of small constant maps |
| CasADi 3.7.0 | 3.6% | ? | Constant maps and sets at the start, 1.5% | – | The same |
| CryptoMiniSat 5.11.21 | 1.4% | ? | `std::sort` with own comparisons | – | Nothing |
| LDC, lib2geom, Netgen, toulbar2, GetDP, PROJ, primesieve | up to 0.5% | ? | Nothing | – | Nothing |
| PCL 1.15.1, Qbs 3.1.2, SFCGAL 2.2.0 | ? | ? | Builds not finished | – | Profile them |

- **Binaryen** gains in one input of three, `limit-segments` (1.31 and 1.28). A first run missed its control. Repeated on 31 December, all three together gave 1.08 to 1.12, and 1.02 to 1.04 without `limit-segments`, so say that beside the number. Its own tests give the same result with our standard types as with `std`: 568 of 583 pass.
- **How far to trust it:** ten rounds, good to 1 to 2% for these inputs. Each project has one to three inputs, mostly small ones that come with it. Five timed projects say nothing about how often switching helps. All were expected to use containers a lot. One PC.

**What the 19 have in common.** The share is the mean over all 19:

| Part | Mean share | Projects with at least 0.1% | With at least 1% | Mostly in |
| --- | --: | --: | --: | --- |
| Hash tables | 3.0% | 7 | 4 | CVC4 28%, Binaryen 20%, Ceres 4%, OpenSCAD 2% |
| Sorts | 2.1% | 8 | 4 | BamTools 27%, GATB-Core 8%, Ceres 3%, CryptoMiniSat 1% |
| Ordered sets and maps | 2.1% | **13** | **8** | vcflib 13%, Ceres 7%, Binaryen 6%, LFortran 3%, BamTools 3%, CasADi 2%, CVC4 2%, OpenSCAD 1% |
| Searches | 2.0% | 7 | 2 | mold 33%, SolveSpace 3% |
| Heaps | 0.05% | 1 | 0 | GATB-Core 0.8% |

**Popular packages at random.** 23 were profiled. Median 0%, highest avogadrolibs with 12.6%, then KDE's kcodecs with 5.5%, ZXing 3.9%, apt and podofo 2.5%. Most popular C++ software gains nothing from faster containers, and no wording of ours should suggest that.

**Not known for any project:** time in `vector` growth, `string`, streams, `function` and `shared_ptr`. The profiles count these as the program's own code. A second look at the same profiles for `std::vector<…>::_M_realloc_insert`, `memmove` below it and `std::string` would be cheap, and tells if the scope is right.

## What to tune, in order

**Which goes first is a judgement.** Counting the 11 published projects and these 19 together:

| | Projects with at least 1% | With at least 7% | What we change today |
| --- | --: | --: | --- |
| Ordered sets and maps | 16 of 30 | SymEngine, Assimp, GEOS, HiGHS, vcflib, Ceres | A lot in most of the 11, no gain in vcflib and Ceres |
| Hash tables | 11 of 30 | SymEngine, fastBPE, Assimp, GEOS, OpenFst, Draco, CVC4, Binaryen | A lot, except finds of strings and pairs |
| Sorts | 9 of 30 | Assimp, GEOS, Clipper2, BamTools, GATB-Core | Nothing, unless the elements are plain numbers |

- **The report on the 19 projects puts small ordered maps first,** because ordered maps are used in the most projects. That rests on the counts above. "Small" is weaker: the profiles don't contain sizes, and only vcflib was looked at by hand.
- **This list puts sorting records first.** Sorts took 0.96 to 1.05 times as long as `std` in most published projects. Two functions, `sort` and `stable_sort`, cover nearly all the calls. Faster sorting could give a larger gain in fewer projects.
- For a project where the hot sorts are short or comparing takes most of the time, try small maps first.

### 1. Sorting records

Hot in **BamTools, GEOS, Clipper2, Assimp, GATB-Core and Gmsh** (27% to 5% of the run time), and 1 to 3% in bedtools, Ceres and CryptoMiniSat. In GEOS's coverage union it is 44% of the run time. We change nothing there, because `vibes::sort` only vectorises plain numbers with `<` or `>`, and hands everything else to `std::sort`.

The profiles give the cost of all sorts together. The table gives individual calls to check, with element sizes on 64-bit Linux using libstdc++ 15. Only the Clipper2 lengths were counted on the benchmark input.

| Project and call | Bytes | Order | Elements per call |
| --- | ---: | --- | --- |
| BamTools 2.5.3, `stable_sort` of `BamAlignment` | 344 | Name, or reference ID then position with unmapped reads last | Up to 500,000 per buffer by default |
| GEOS 184d217, `geounion::CoverageUnion::sortRings` | 8 | Ring pointers by decreasing Hilbert code at level 12. Each comparison encodes both envelopes | One per ring, e.g. 262,144 on a 512 by 512 grid of squares |
| Clipper2 4be4655, `IntersectListSort` | 32 | Decreasing y, then increasing x | 1 to 73,615 observed, median 8,111.5 |
| Assimp 443680b, `SpatialSort::Finalize` | 20 | Distance to a plane, a float by default | One per position added before finalising. Lengths still needed |
| GATB-Core 1.4.2, `Repartitor::computeDistrib` | 16 | Pairs of unsigned 64-bit integers by decreasing first field | 4 raised to the minimizer size, 1,048,576 at the default of 10 |
| Gmsh fcce4da, `GModel::pruneMeshVertexAssociations` | 8 | Stable order of vertex pointers by vertex number | Before removing duplicates. Dense numbering uses buckets instead. Check which sort is hot in Gmsh |

In this GEOS version the C entry point `GEOSCoverageUnion_r` calls `coverage::CoverageUnion`. Check the C++ ring sort directly.

**Clipper2 depends on the order of ties.** The counts use the [complex polygon input](https://github.com/gkju/stl-vibes/blob/repeat-real-programs/bench/programs/inputs/clipper2.cpp) and seed 1, from 1,000 to 7,000 vertices in steps of 1,000. Of 64,589,227 intersections in 4,164 sorts, 64,492,668 were in calls with more than 512 elements. The two stable sorts have different sizes. Seven calls ordered 663 to 4,662 minima pointers and 94 ordered 2 to 338 horizontal segments.

On the first pair of polygons, reversing only the groups of equal coordinates after `std::sort` changed the number of paths from 2,332 to 2,324 and the area from 343,983.5 to 343,906.5 (Clang 21.1.8, libstdc++ 15, AVX2, glibc). Two block partitions also changed the result. Check the polygons even when the list is sorted and every element is present. The C++ standard leaves the order of ties open.

**Approaches to test**

- **Any comparator, small trivially copyable elements:** a partition without branches, as in [pdqsort](https://github.com/orlp/pdqsort) or block quicksort, small sorts with fixed networks, and pattern detection. No vector code needed, so it helps every CPU. Published gains over introsort are around 2 for random numbers, and less for dear comparators.
- **Comparators that only look at a number:** sort pairs of key and index with the vector sort, then move the records once. A compiler can't tell us the key, but `ranges::sort` with a projection does, and the switching tool can read simple comparators such as `a.x < b.x`.
- For **large records** such as BamTools alignments, stably sort the positions, then move the records along the permutation cycles. Include the cost of indirect comparisons and the extra space for positions.
- **Orders by two or three numbers,** as with coordinates: a first pass by the first key, then runs of equal keys.

If all the sorting in the profile took half as long, GEOS's coverage union would gain about 1.28× and BamTools about 1.16×.

### 2. Small ordered maps

SymEngine, Cppcheck and Gmsh make and destroy maps of 1 to 8 elements. LFortran and CasADi do it with constant ones. vcflib finds one of 5 short and one of 47 long names 235 times for each record, and nearly always the key is there. `map::find` or `operator[]` is among the hottest calls of 10 of the 19 projects, with short text or pointers as keys.

- **Start with vcflib's pattern as a benchmark,** because a whole program shows it: the same few strings found again and again, and a map that is cleared and filled with 16 short keys. With AVX2 it is 2% slower than `std`, and the program is 2.1 times as large.
- [How many allocations they take](../bench/allocations/README.md) is counted, and has a list of what to try.
- [Code size](gaps.md#code-size) and [the first block](gaps.md#memory) probably matter more here than the search. No counter has shown yet which of them costs vcflib its gain.
- Whether its long names start alike wasn't checked. If they do, the branch `strings-with-a-common-start` is made for them.

### 3. Finding strings, pairs and pointers in hash tables

The largest part that is left in fastBPE (26%), then SymEngine, Assimp and GEOS. CVC4 (28%, pointers) and Binaryen (20%, texts and names) have more, and CVC4 was never timed. fastBPE looks up strings, and pairs of strings or numbers, in large tables. So the rest is probably cache misses and hashing, but no counter has confirmed that.

- 32-bit element numbers instead of pointers in `unordered_*`: a prototype filled 5 to 15% and found 7 to 18% faster with 174,000 strings.
- With numbers as keys, stay on the current design. Twelve hash tables were compared, and none was better throughout.

### 4. Ordered maps with own comparators or smart pointers as keys

SymEngine (`map<RCP, …>`), GEOS (coordinates), Assimp. A comparator can't be vectorised, so each step of the search waits. With GCC, finds in 1,000 smart pointers took 56 ns against 46 for `std` (one measurement, 29 December). Ideas: cache the first number of the key in the node if the comparator allows it, compare two places at once, and shorter code around the comparator.

### 5. Heaps and `priority_queue`

Not hot in any of these projects (0.8% in GATB-Core at most), though solvers and graph programs use them. The branch `priority-queue` is ready. Look for a project first.

## Profiling a new project

```sh
perf record -g -F 999 taskset -c 2 ./program input      # build with -O3 -g -fno-omit-frame-pointer
perf report --no-children -g caller --percent-limit 1
```

`bench/blind/stacks.py` on the branch `blind-study` adds up the samples by STL part. Below 10% in the STL a project can't gain more than 1.11×.
