# Fitted containers in existing programs

Does a layout picked from a recording make existing programs faster? These rules, the programs and the inputs were fixed before anything on this page was recorded or timed, except bedtools, which was tried first.

## Rules

1. **Programs come from the fixed list** that the comparison of our plain containers uses. It was chosen by field and reputation, before any profile. Nothing is added because it looks good.
2. **All of them are considered.** A program is recorded and timed if its profile shows 2% or more of the time in one `std::set` or `std::map` whose keys are numbers, pointers or small pairs in their usual order. A share of `s` can make a program at most `1 / (1 - s)` times as fast.
3. **The tool picks the type** from a recording on one input. The times are taken on another input.
4. **One choice for each container type**, made at compile time. Only edits that the fast containers need as well are allowed.
5. **The output has to be the same** as the original's.
6. **Every result stays**, also if the tool says to keep the tree, if the program gets slower, or if a type does not fit.

## Programs

| Program | Container and its share of the time | Recorded on | Timed on |
|---|---|---|---|
| bedtools `intersect` | `map<long, vector<Record*>>`, 24% | RefSeq exons with AluY repeats | GERP elements with simple repeats |
| SymEngine `series` | `map<int, Expression>`, 14% | Half as many terms | Its own benchmark, 1,000 terms |
| GEOS `perf_iterated_buffer` | `set<Node*>`, 4% | Another polygon | Its own polygon |
| Gmsh, 3D meshing | `set<unsigned long>`, 4% | `vulp5` | `eddyblade3d-1` |
| Ninja, `-n` on generated manifests | `map<Edge*, Want>`, 3% | 750 targets, seed 1 | 1,500 targets, the default seed |

Left out by rule 2:

- **Keys that do not fit:** HiGHS spends up to 54% in a `multimap<double, int>`, and there is no fitted `multimap`. Assimp has 28% in maps from three floats and from vertices, QuadriFlow 5% in a map from edges of a graph, GEOS Voronoi 8% in a set of points, and ns-3 orders its events by a struct. SymEngine's other benchmarks and most maps of GEOS compare objects with functions of their own.
- **Less than 2% in any one container with keys that would fit:** ZPAQ, Draco, fastBPE, CDT, Clipper2, Infomap, OpenFst, Cppcheck, JSON for Modern C++, and the other commands of bedtools.

Programs of the second list are added by the same rule once they are profiled.

## What the tool picked

From the recordings, before any timing:

| Program | What the recording shows | Picked |
|---|---|---|
| bedtools `intersect` | Lookups, half of them for 7 keys. The rest of the keys lie in dense ranges | `dense<73, 314715>` |
| SymEngine `series` | 499 exponents without gaps, and 98% of the calls change one that is there | First `dense<>`, now the tree, see below |
| Ninja, `map<Edge*, Want>` | 40,900 addresses, almost uniform. A third of the lookups go to 1% of them | The tree |
| Ninja, running commands, `map<const Edge*, int64_t>` | 24,400 addresses, almost uniform. Each is added, looked up and erased once | `uniform<>` |
| Gmsh | 128 keys or fewer in each set, on a smooth curve | The tree |
| GEOS | About 800 addresses in each set, nearly uniform, and only ever inserted | The tree |

The tool notes that bedtools, Gmsh, GEOS and the second map of Ninja never use the order, so a hash table would also do there. Fixed ranges and tables are not offered for addresses, because these change with every run. Only the containers listed here are swapped, and the output of every version is the same as the original's.

**A change after a first look at SymEngine.** The tool compared its choice only with `fastmap`. Its replay had `dense<>` 1.37 times as fast as that, but no faster than `vibes::map`. A trial run of the program then showed `vibes::map` ahead of `dense<>`. So the tool now asks a fitted type to beat both trees. All versions of SymEngine are timed, also the first choice. The other choices stay the same.

## Results

Whole programs, GCC, medians of 11 runs in random order. Speed relative to std:

| Program | std | `vibes::set` or `map` | `fastset` or `map` | Picked by the tool |
|---|--:|--:|--:|---|
| bedtools `intersect` | 34 ms | 1.06× | 1.03× | **1.24×**, `dense<73, 314715>` |
| SymEngine `series` | 65 ms | 1.33× | 1.29× | **1.33×**, tree |
| GEOS, iterated buffer | 587 ms | 1.04× | 1.03× | **1.04×**, tree |
| Gmsh, turbine blade | 584 ms | 1.06× | 1.06× | **1.06×**, tree |
| Ninja, dry run | 852 ms | 1.03× | 1.01× | **1.03×**, `uniform<>` for one map, tree for the other |

- **Only bedtools gains from knowing the keys.** Everywhere else the plain trees are as good.
- **SymEngine with the first choice of the tool**, `dense<>`, runs at 1.19×, so slower than both trees.
- **Ninja** differs by less between the last three versions than between two runs of the same one.

The middle half of the runs lies within 4% of the median for every version, except `fastmap` in SymEngine with 9%. The inputs were not the ones recorded. The sets are small enough for the L2 cache, except perhaps the 40,900 entries of Ninja, and it is not known which core group and L3 cache the runs were on. [results/real.csv](results/real.csv) has every run.
