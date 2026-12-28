# When is it worth knowing the keys?

Recordings and timings from five real programs and from made-up keys. "The trees" are `vibes::set`, `vibes::map`, `fastset` and `fastmap`, which know nothing about the keys. A "fitted" type is one of `uniform<>`, `quantiles<>` and `dense<>`.

**In short:** A fitted type is worth it if the program spends 10% or more of its time in one set, if nine keys in ten follow the pattern, and if the set has a few hundred keys or more. In real programs that is rare. Of five, only bedtools gains much.

## Whole programs

![Speed of five programs relative to std](real-programs.svg)

| Program | std | `vibes::set` or `map` | `fastset` or `map` | Fitted |
|---|--:|--:|--:|---|
| bedtools `intersect` | 37 ms | 1.06× | 1.04× | **1.24×**, `dense<73, 314715>` |
| SymEngine `series` | 65 ms | 1.33× | 1.29× | **1.34×**, `dense<>` |
| GEOS, iterated buffer | 612 ms | 1.03× | 1.03× | – |
| Gmsh, turbine blade | 659 ms | 1.03× | 1.05× | – |
| Ninja, dry run | 957 ms | 1.02× | 1.01× | 1.02×, `uniform<>` for one map |

In SymEngine the fitted type and `vibes::map` differ by less than two runs of the same version, and so do all versions of Ninja but std. The tool keeps the tree in SymEngine, because `dense<>` did not beat it in the recording it saw.

Most of these programs spend little time in the containers that were swapped, and the plain tree already saves most of that:

![Share of the run time spent in the containers](what-is-left.svg)

| Program | Calls | `std`, ns a call | Faster tree | Best fitted type | Keys | Why a fitted type does or doesn't help |
|---|--:|--:|--:|---|--:|---|
| bedtools | 780,000 | 8.4 | 5.1 | **1.4**, `dense<>` with fixed numbers | 13,500 | Whole numbers in three dense ranges. Most lookups find nothing, which a bitmap knows at once |
| SymEngine | 505,000 | 10.7 | 4.0 | **2.9**, `dense<>` | 999 | Exponents without gaps, but visited in order, which a tree is good at too |
| GEOS | 823,000 | 32.0 | **12.0** | 16.8, `uniform<>` | 640 | Addresses. Each set is small, filled once and thrown away, so the buckets don't pay for themselves |
| Gmsh | 1,051,000 | 22.8 | **6.5** | 10.0, `quantiles<>` | 290 | Few keys in about ten clusters |
| Ninja, wanted edges | 532,000 | 53.5 | 12.7 | **8.1**, `uniform<>` | 87,000 | Addresses, almost uniform |
| Ninja, running edges | 261,000 | 66.4 | 16.4 | **10.4**, `uniform<>` | 52,000 | The same |

These are medians of nine replays of the recorded calls, outside the program. In Ninja `uniform<>` wins by a third, but with the plain tree both maps together are only 1.2% of the run time.

**These shares miss something.** By this count SymEngine could run at most 1.09× as fast, but it reaches 1.34×. `std::map` made the processor mispredict 2.4 million branches in a run, and our trees make it 0.05 million. A misprediction also holds up the code after the call, which is the likely reason. So a profile can understate what a container costs.

## What the keys look like

![Distribution of the keys in six containers](real-keys.svg)

- **Only SymEngine and Ninja** come close to a simple shape.
- **bedtools** has steps, and what is looked up differs from what is stored: 70% of the lookups go to 1% of the keys, all near the low end.
- **GEOS and Gmsh** have a smooth shape from afar, but every step is a cluster.
- **The order** of the keys is never used in bedtools, GEOS, Gmsh and one map of Ninja. A hash table would do there.

## What decides the gain

**The number of keys.** With 16 keys only dense numbers gain. Uniform keys gain from 64 on, a bell curve from about 1,000 when finding keys and 16,000 when inserting them.

![Speed against the number of keys](size.svg)

**How many keys fit.** Here a part of the uniform keys was replaced by random clusters:

![Speed against the share of clustered keys](misfit.svg)

- One stray key in ten halves the gain of `uniform<>`, and takes all of it from `quantiles<>` when finding keys.
- The worst place is just before the set gives up: `quantiles<>` finds keys at 0.56× the speed of a tree with 30% of them in clusters.
- The set used to give up when half of the keys would not fit. It now does at a quarter, because searching was slower than in a tree in between. Clustered `float` keys show the trade: finding one went from 0.52× to 0.94× the speed of `fastset`, and inserting from 1.04× to 0.71×.

**Whether the profile is right.** Each row is a type chosen for one shape, each column the shape that came:

![Speed when the keys have another shape than recorded](wrong-profile.svg)

- **The wrong type costs 13% to 23%** on average over these five operations. Single ones cost more: `lower_bound` in a wrong `dense<>` runs at 0.66×, and walking through all keys at 0.27×.
- **The column for drifting keys has a fault.** Half of its `lower_bound` searches, one of the five operations, were for keys past the end of the set. It is being measured again, see the [corrections](../../CORRECTIONS.md).
- **A uniform fit is forgiving.** It still wins for a bell curve and for a window that moves.
- **Fixed numbers cut both ways.** Inserting is 1.35× as fast as with a `uniform<>` that finds its own, and 2.7× with `dense<>`. But erasing a uniform key and inserting another takes 2.8 times as long.

## A rule of thumb

1. Look at the profile first. Below 10% in one container, take the plain tree and stop.
2. Record it. `tools/profile` prints how many keys do not fit. Above 10%, expect little.
3. Trust the replay and not the shape. The tool only suggests a fitted type that beats both trees by 10%.
4. If the order is never used, try a hash table as well.

## How it was measured

One Ryzen 9 9950X3D under WSL, GCC, while other programs kept one to three of its 32 hardware threads busy.

- **Whole programs:** 30 runs of each version in random order, in three batches. Every run starts a fresh copy of the program with a random amount of environment variables. Before that, SymEngine with `dense<>` ran at 1.19× in all 11 runs of one day, and at 1.32× to 1.36× after a restart. Where the program lay in memory is the likely cause. Branch misses are from 30 separate runs under `perf`.
- **Made-up keys:** seven rounds in random order, medians, 32-bit keys, with [bench.cpp](../bench.cpp). [sweep.csv](sweep.csv) has the medians, and [programs.csv](programs.csv) every run of the programs.
- **Not covered:** maps in the made-up part, sets larger than 65,536 keys, and other processors.

[plot.py](plot.py) draws the plots from these files, the replays and a summary of the recorded keys. The recordings themselves are too large for this folder.
