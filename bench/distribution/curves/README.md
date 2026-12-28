# Uniform buckets for keys that are not uniform

`dist::uniform<>` finds a key's bucket with one multiplication, but only keys that are spread evenly fit into its buckets. If `F(k)` is the share of the keys below `k`, then the values `F(k)` are always spread evenly. So any set of keys can use these buckets if `F`, the empirical distribution function, can be approximated cheaply enough. This page compares ways to do that.

**In short:** The best way is a table of equally wide cells with a straight line in each. It is now `dist::pieces<>`. With 65,536 keys of 32 bits it finds keys 1.2× to 3.3× as fast as our faster tree in six of eight shapes. Below about ten thousand keys only sets that are searched much more often than changed gain, and none of the five recorded real programs does. If the order of the keys doesn't matter, our hash table is the better choice for whole numbers. For `double` keys both are about as fast.

## The approximations

| Name | How `F` is approximated | Known from |
|---|---|---|
| One line | One multiplication, `dist::uniform<>` | |
| 32 quantiles, 1,024 quantiles | A line between neighbouring quantiles, after a SIMD search for the right ones. 32 is `dist::quantiles<>` | |
| Long lines | Lines of any length, each as long as it can be while it is off by at most one bucket. Finding the right one takes a search | [PGM-index](https://github.com/gvinciguerra/PGM-index), Ferragina and Vinciguerra, VLDB 2020 |
| 256 cells | Equally wide cells, found with a multiplication. The line of a cell starts where the last one ended | Kraska et al., SIGMOD 2018 |
| Growing cells | The same, with more cells if the keys need them | |
| 256 log cells | The same after a logarithm | |
| Nested cells | A cell whose line fits badly is cut into cells again | [ALEX](https://github.com/microsoft/ALEX), Ding et al., SIGMOD 2020 |
| **Cells with own lines** | Growing cells in which each line goes from the first to the last key of the cell, so gaps between clusters take no buckets. One line if that is enough. `dist::pieces<>` | Ours, after Kraska et al. |

All of this is our own code after the ideas in the papers. The published structures are only used to compare with, and `fetch.sh` downloads them.

`F` has to keep the order after rounding too, or the set would lose keys. Every line is cut off at the start of the next one, and the tests check that on random and on bad inputs.

## The mapping alone

![Time for a key against the share of keys without a place](mapping.svg)

| Approximation | Uniform keys, ns | Bell curve, ns | uniform | bell | lognormal | two bells | clustered | 10% in one cluster |
|---|--:|--:|--:|--:|--:|--:|--:|--:|
| one line | 2.0 | 2.0 | 0.0% | 5.6% | 92.1% | 36.0% | 97.9% | 0.7% |
| 32 quantiles | 7.2 | 7.3 | 0.0% | 0.9% | 2.4% | 2.8% | 97.9% | 0.7% |
| 1,024 quantiles | 12.5 | 12.5 | 0.0% | 0.0% | 0.1% | 0.0% | 3.7% | 0.0% |
| long lines | 12.5 | 12.4 | 0.0% | 0.0% | 0.0% | 0.0% | 0.0% | 0.0% |
| 256 cells | 4.2 | 4.2 | 0.0% | 0.0% | 4.5% | 0.0% | 97.8% | 0.7% |
| growing cells | 4.2 | 4.2 | 0.0% | 0.0% | 0.0% | 0.0% | 97.7% | 0.7% |
| 256 log cells | 5.3 | 5.3 | 0.0% | 0.1% | 0.1% | 5.8% | 96.4% | 0.0% |
| nested cells | 4.8 | 5.7 | 0.0% | 0.0% | 0.1% | 0.1% | 96.3% | 0.0% |
| cells with own lines | 2.0 | 5.1 | 0.0% | 0.0% | 0.4% | 0.0% | 0.0% | 0.7% |

The times are for keys that wait for each other, as when the next key depends on the last result. The shares are of 65,536 keys that find their bucket and its neighbour full. Such keys go into a tree.

- A search is what makes an approximation slow. The long lines fit everything, but finding the right one takes 12 ns. A whole lookup in our tree takes about 20 ns when it waits for the last one, so little is left for the bucket.
- Cells need no search, only one more load. But if a line has to start where the last one ended, then gaps between clusters use up the buckets. That is why 98% of the clustered keys don't fit with 256 cells and why they fit with cells that have their own lines.
- Fitting `pieces<>` costs 3 to 6 ns a key each time the set is rebuilt.

## In a set

![Speed of finding keys](find.svg)

![Speed of inserting keys](insert.svg)

Speed of `pieces<>` against the faster of `vibes::set` and `fastset`:

| Keys | | uniform | bell | lognormal | two bells | clustered | 10% in clusters | ascending | drifting |
|---|---|--:|--:|--:|--:|--:|--:|--:|--:|
| 65,536, 32-bit | Find | **3.08×** | **1.85×** | **1.82×** | **1.66×** | **1.23×** | 1.06× | **3.34×** | 0.87× |
| 65,536, 32-bit | Find, waiting | **1.76×** | **1.28×** | **1.37×** | **1.30×** | **1.24×** | 1.00× | **1.75×** | **1.27×** |
| 65,536, 32-bit | `lower_bound` | **1.83×** | **1.22×** | **1.49×** | **1.39×** | **1.13×** | 0.97× | **2.50×** | **1.18×** |
| 65,536, 32-bit | Insert | **1.63×** | 1.06× | **1.38×** | **1.37×** | **1.13×** | 0.63× | 0.89× | 0.94× |
| 65,536, 32-bit | Replace | **7.64×** | **5.26×** | **5.35×** | **4.76×** | **2.97×** | **3.13×** | 1.04× | **1.25×** |
| 65,536, 32-bit | Walk over all | 1.07× | 0.89× | **1.11×** | 1.10× | 0.81× | 0.62× | 0.48× | 0.77× |
| 65,536, 64-bit | Find | **3.70×** | **2.50×** | **2.30×** | **2.32×** | **1.74×** | **1.54×** | **3.56×** | **1.30×** |
| 65,536, 64-bit | Insert | **1.31×** | **1.25×** | 0.93× | **1.14×** | 1.07× | 0.63× | 0.93× | 0.93× |
| 65,536, `double` | Find | **2.08×** | **2.35×** | **2.24×** | **2.27×** | **1.19×** | **1.49×** | **2.07×** | 1.10× |
| 65,536, `double` | Insert | 0.94× | **1.38×** | 1.03× | **1.20×** | 1.02× | 0.75× | 0.49× | 1.05× |
| 4,096, 32-bit | Find | **2.24×** | **1.30×** | **1.38×** | **1.33×** | **1.30×** | 0.78× | **2.49×** | 0.50× |
| 4,096, 32-bit | Insert | **1.25×** | 0.98× | 0.77× | 0.89× | 0.91× | 0.50× | 0.64× | 0.86× |
| 4,096, 64-bit | Find | **2.84×** | **1.85×** | **1.73×** | **1.66×** | **1.74×** | **1.17×** | **2.76×** | 0.94× |
| 4,096, 64-bit | Insert | 1.09× | 0.88× | 0.85× | 0.82× | 0.86× | 0.52× | 0.65× | 0.83× |
| 1,024, 32-bit | Find | **2.55×** | **1.20×** | **1.19×** | **1.37×** | **1.52×** | 0.84× | **2.60×** | 0.90× |
| 1,024, 32-bit | Insert | 1.10× | 0.83× | 0.63× | 0.74× | 0.89× | 0.77× | 0.52× | 0.70× |
| 1,024, 64-bit | Find | **2.97×** | **1.64×** | **1.79×** | **1.91×** | **2.05×** | **1.23×** | **3.11×** | **1.31×** |
| 1,024, 64-bit | Insert | 1.04× | 0.81× | 0.64× | 0.72× | 0.94× | 0.81× | 0.51× | 0.73× |
| 1,024, `double` | Find | **1.77×** | **1.87×** | **1.86×** | **1.85×** | **1.86×** | **1.28×** | **1.83×** | **1.28×** |
| 1,024, `double` | Insert | 0.87× | 0.85× | 0.86× | 0.77× | 0.93× | 0.60× | 0.40× | 0.69× |
| 256, 32-bit | Find | **1.57×** | 0.56× | 0.49× | 0.76× | 0.86× | **1.15×** | **1.63×** | 0.60× |
| 256, 32-bit | Insert | **1.37×** | 0.93× | 0.44× | 0.54× | 0.69× | **1.29×** | 0.43× | 0.89× |
| 256, 64-bit | Find | **1.99×** | 0.90× | 0.70× | 1.08× | **1.19×** | **1.53×** | **1.91×** | 0.98× |
| 256, 64-bit | Insert | **1.23×** | 0.89× | 0.45× | 0.54× | 0.68× | **1.18×** | 0.42× | 0.88× |

"Waiting" lookups depend on the result of the one before. "Replace" erases a key and inserts a new one.

## Where it loses

- **Small sets.** With 1,024 and 4,096 keys it still finds keys faster in most shapes, but inserting is up to twice as slow as in the tree, because the table is made anew each time the set grows. With 256 keys that aren't uniform the tree is usually better at both.
- **Real programs.** In the recordings of bedtools, GEOS, Gmsh, Ninja and SymEngine it never was the fastest type. GEOS and Gmsh build hundreds of sets with 300 to 600 keys each, and in the others the keys are dense or uniform, so a simpler type does better. The numbers are in [structures](../structures/README.md).
- **Uniform keys with 10% in clusters.** Inserting is only 0.6× as fast as in the tree. `uniform<>` is better there, and leaves the clusters to the tree.
- **Ascending and drifting keys.** New keys always come after the last line, so inserting is slightly slower than in the tree.
- **Uniform keys.** `uniform<>` inserts faster, because it has nothing to fit. For uniform `double` keys it also finds keys faster, 3.5× against 2.1×, because it works with the values. `pieces<>` works with their bits, which aren't uniform.
- **Memory.** It takes 1.2 to 2 times as much as `fastset`.

## Published structures

ALEX, LIPP and the PGM-index are slower than our trees in most of these tests. ALEX is faster for ascending keys, up to 2.4×, and for uniform keys when each lookup waits for the last one, 1.3× to 1.4×. LIPP finds ascending whole numbers up to 2.3× as fast, and uniform `double` keys 1.2×. The dynamic PGM-index inserts ascending keys up to 1.3× as fast. `uniform<>` finds keys faster than any of them, except for ascending keys that wait for each other, where ALEX is faster. They were made for many millions of keys, and nothing here is that large. LIPP takes about 2.6 GB for any set, so it was only run with 65,536 keys. The static PGM-index is a sorted array that has to be built again after a change, so it has no number for inserting.

Two problems came up. ALEX needs small changes to compile as C++20, which `fetch.sh` makes. And it gave wrong answers for some 64-bit keys above 2^53, since it turns keys into doubles.

## How it was measured

Ryzen 9 9950X3D under WSL, GCC 15.2, `-O3 -march=native`. Each number is the median of five rounds for sets and for the mapping, in random order, each in a process of its own on one core. Other work ran on the machine at the same time, on up to five other cores. The files are `mapping.csv` and `sets.csv`, which has the other key types and all operations.

```
sh fetch.sh published
g++ -std=c++20 -O3 -march=native -I../../../include map.cpp -o map
g++ -std=c++20 -O3 -march=native -fopenmp -DCURVES -I../../../include -isystem published ../bench.cpp -o sets
python3 plot.py
```
