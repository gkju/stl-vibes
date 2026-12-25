# How much did the profile buy?

**Profile-guided data structures · First experiments · Ryzen 9 9950X3D · 25 December 2026**

On a regular grid, a verified permutation sorted SciPy product rows about three times as fast as the same C++ source built with the same compiler. A handwritten rule derived from the stencil predicted **exactly the same permutation**. The optimization is useful. On that input, the practical contribution of profiling is finding the permutation without knowing the geometry.

The distinction also matters in Dijkstra. Replacing the binary heap helped on terrain and road networks. Collecting a relaxation trace rarely improved on using the weights already in the graph. The clearest additional benefit of a learned choice appeared in an exploratory waveguide experiment, where training identified a second useful row width.

![Paired median speedups and interquartile ranges for both cache domains](results/9950x3d/baselines.svg)

### How to read the measurements

Four single-process runs used logical CPUs 4, 20, 20 and 4, in that order. Windows reported 96 MiB of shared L3 for CPU 4 and 32 MiB for CPU 20. Each case used two warmups and nine randomized complete rounds per session. Values below are medians of **baseline time divided by candidate time in the same round**. Values below 1 mean a slowdown. Each CPU contributes 18 ratios per comparison. Brackets give the middle 50% of observations. These are descriptive spreads on one machine. CPU choice changes more than L3 size, and clocks and other work were uncontrolled.

The [12,744 measured calls](results/9950x3d/) include negative controls, instrumentation and decoder batches. [Combined results](results/9950x3d/combined.csv) include median milliseconds, median absolute deviation, paired quartiles and Windows thread cycles. The [protocol](docs/PROTOCOL.md) specifies all timing boundaries and [source records](docs/SOURCES.md) identify the data. The two requested prototype files were unavailable. This is an independent replication with different inputs and implementations.

## 1. Learning the order of a sparse product

SciPy emits a CSR product whose rows need not be sorted. A consumer that requires sorted columns can call `C.sort_indices()`. If the order of first encounters repeats, a row's sorted positions can repeat even as every column ID changes. A table indexed by row length predicts a source position for each output position. Before accepting a prediction, the kernel checks that it is a permutation and that its selected keys are strictly increasing. All payloads travel with their keys. Rejection leaves the row intact for SciPy.

The experiment runs the actual SciPy `A @ A` and `sort_indices()` method. The harness binds that method's low-level sort call to a compiled overload in SciPy 1.16.3's `csr.h`. The unmodified function from the same header is the matched source control. The installed wheel remains the application baseline. This is a local kernel integration for contiguous int32 indices and float64 values, with no system-wide SciPy patch. Timings include the binding overhead.

### First reproduce the direction of the grid result

The table compares the offline AVX-512 implementation with the installed wheel and with matched GCC source. Product timing includes multiplication and sorting. The sort-only experiment excludes creating a fresh unsorted copy.

| Input and phase | 96 MiB vs wheel | 32 MiB vs wheel | 96 MiB vs source | 32 MiB vs source |
|---|---:|---:|---:|---:|
| 128² grid, sort | 3.66× | 3.13× | 3.01× | 2.90× |
| 128² grid, product | 1.52× | 1.45× | 1.40× | 1.30× |
| 320² grid, sort | 4.05× | 3.27× | 3.21× | 2.76× |
| 320² grid, product | 1.55× | 1.43× | 1.40× | 1.33× |
| Waveguide A², sort | 2.67× | 2.39× | 2.28× | 2.30× |
| Waveguide A², product | 1.23× | 1.33× | 1.25× | 1.41× |
| Waveguide AᵀA, sort | 2.09× | 2.03× | 1.84× | 1.87× |
| Waveguide AᵀA, product | 1.31× | 1.24× | 1.26× | 1.26× |

On CPU 4 the 320² grid had 102,400 rows and 1,324,804 product entries. Median sort times were 4.685 ms in the wheel and 1.157 ms with the vector policy. The matched-source speedup was 3.21× [3.04, 3.25]. Whole-product medians were 11.421 ms and 7.417 ms. The grid trend agrees with the preliminary account. These measurements do not establish its exact ratios.

### What the controls reveal

- **Geometry explains the regular case.** Grid80 training accepted only width 13. The symbolic five-point traversal predicts the same 13 positions. All 99,856 attempts on the 320² product succeeded. Comparing the vector policy directly with the stencil gives 1.00× [0.96, 1.02] and 1.09× [0.94, 1.14]. Both run the same algorithm with the same active pattern. Their observed timing differences illustrate the noise floor.
- **SIMD helped unevenly.** With an identical grid model, AVX-512 versus scalar was 1.27× [1.22, 1.32] on CPU 4 and 1.03× [0.93, 1.15] on CPU 20. The vector path permutes up to 16 keys and their double payloads, with masked tail loads. Wider predictions use the scalar verifier.
- **Online state handles unseen structure.** The nine-point test produced no offline attempts. An online cache keeping the last permutation per width achieved 3.04× and 3.12× versus matched source. On randomly renumbered vertices the offline predictor missed all 35,344 attempts. The online version fell to about 0.71× on both CPUs. A 32-row pause after four consecutive misses reduced the penalty, with ratios of 0.96× and 0.95× versus the wheel.
- **Compiler effects are large enough to matter.** On the 320² grid the unmodified GCC sorter alone beat the wheel by 1.25× and 1.19×. With GCC PGO on both implementations, the vector policy still provided 2.98× and 2.58× over the PGO source sorter. The compiler profile was trained on the training workloads for the entire multi-policy library. The installed wheel remained unchanged.

### Real matrices expose a transfer failure

A model trained on 3elt² accepted no width under the requirement of at least eight examples and at least 50% modal frequency. It therefore made zero predictions on all five held-out SuiteSparse matrices. A ratio near one for that model measures the dispatch and fallback overhead.

| Held-out A² | Online hits / rows of width ≥ 2 | Online vs wheel, 96 MiB | Online vs wheel, 32 MiB |
|---|---:|---:|---:|
| fe_4elt2 | 4,413 / 11,143 | 0.87× | 0.85× |
| cti | 2,507 / 16,840 | 0.81× | 0.82× |
| dw8192 | 7,375 / 8,192 | 2.19× | 1.97× |
| bcsstk18 | 813 / 11,214 | 0.96× | 0.98× |
| thermal1 | 0 / 82,406 | 0.79× | 0.78× |

**Exploratory follow-up.** After noticing the dw8192 result in the pilot, we trained on the smaller [dw2048](https://sparse.tamu.edu/Bai/dw2048) problem. Matrix names alone would have caused leakage. Ignoring header comments, dw4096 contains exactly the same numerical payload as [dw8192](https://sparse.tamu.edu/Bai/dw8192). The training and test files used here have different shapes and numerical payloads.

The waveguide profile accepted widths 13 and 21 and hit on 6,430 of 6,538 attempts. Its width-13 permutation was identical to the grid rule. Allowing the second width yielded a median 1.06× [1.01, 1.11] and 1.07× [1.00, 1.16] over that hand rule on A². The same comparison on AᵀA was 1.00× and 1.01×. The smaller model took about 2.46 ms to fit from an available product. That cost is appreciable compared with the 0.135 ms median vector sort on CPU 4. A fresh waveguide family would be needed for a confirmatory claim. The two labels `dw8192` and `waveguide` reuse the same A² under different training policies.

## 2. Dijkstra and the cost of a wrong window

The benchmark solves full single-source shortest paths with nonnegative integer weights and lazy deletion. A circular queue handles distances within W of the last extraction. A binary overflow heap competes on every pop. The occupancy bitmap skips empty distances. For each graph, three evaluation sources rotate across rounds, and every distance is checked against SciPy. Training uses source zero.

| Evaluation graph | Profile W | Max rule W | Edge p99 W | Profile vs heap, 96 / 32 MiB | Profile vs max, 96 / 32 MiB | Profile vs edge p99, 96 / 32 MiB |
|---|---:|---:|---:|---:|---:|---:|
| Terrain | 64 | 256 | 64 | 2.77 / 2.30 | 0.99 / 0.95 | 1.01 / 1.02 |
| Rare heavy arcs | 64 | 262,144 | 64 | 2.78 / 2.42 | 1.05 / 1.09 | 0.99 / 1.03 |
| Terrain ×256 | 64 | 65,536 | 16,384 | 0.91 / 0.88 | 0.33 / 0.37 | 0.34 / 0.39 |
| New York, held-out sources | 8,192 | 65,536 | 8,192 | 1.98 / 1.71 | 0.99 / 0.98 | 1.01 / 0.98 |
| Colorado, trained on NY | 8,192 | 262,144 | 32,768 | 1.71 / 1.53 | 0.85 / 0.91 | 0.84 / 0.88 |

**A faster queue explains most of the terrain result.** On CPU 4 the terrain medians were 9.156 ms for the heap, 3.368 ms for the profile and 3.312 ms for the maximum rule. The radix heap achieved 2.34× and 2.08× over the binary heap. Profile and maximum selected *different* sizes here, yet their paired speedup was 0.99× [0.97, 1.02] on CPU 4. This reproduces the practical negative finding in a different way.

**The outlier test separates a poor maximum from useful trace information.** Adding one million to 0.1% of directed arcs forced the capped maximum rule to allocate a 1,081,344-byte directory. The profile used 264 bytes. The graph's own p99 chose the same width as the profile. Training on terrain cost about 11.4 ms including an instrumented solve, while selecting the maximum on the held-out graph cost roughly 0.023 ms and the stored-weight percentile cost 0.494 ms. Selection times were measured separately. Online refitting is included in its solve.

**Shift changes the recommendation.** After multiplying the test weights by 256, every successful relaxation spilled on the first evaluation source. The frozen policy lost even to the binary heap. An online refit after the first 1,024 improvements recovered 2.58× and 2.20× over the heap. It still lagged the maximum rule. In Colorado the NY model spilled 55,547 times on the first source, against 1,991 for the graph p99. Choosing from stored weights is the stronger default in these tests.

The four-way heap gave 1.00× over the standard heap on terrain on both CPUs. Writing a 32-bit delta per improvement and tracking queue counts gave 0.96× and 0.95× relative to the uninstrumented heap there. On the roads the corresponding range was 0.93–0.96×. This measures the marginal logging cost during a solve. A dedicated training solve adds its full runtime.

GCC PGO also changed the denominator. The PGO terrain heap ran at about 0.95× of the plain heap on both CPUs. With PGO on both sides, the profiled ring reached 3.24× and 2.53× over the PGO heap. No inference about branch misses follows from that contrast.

## 3. Zopfli can trade cache capacity for space

A Zopfli position holds a length, a distance and up to eight three-byte sublength records. The training encoder counted distance changes before cache truncation. Four slots covered 99.21% of recorded writes, exceeding the preset 95% threshold. For a 32 KiB block this cuts cache payload from 896 KiB to 512 KiB, a **42.9% reduction in this cache**. The compressor still performs a full search if a cached match is incomplete.

| Held-out block | Compressed bytes | Four vs eight slots, 96 / 32 MiB | Median process peak MiB, eight → four | zlib decode µs, CPU 4 |
|---|---:|---:|---:|---:|
| English text | 12,548 | 1.00 / 1.01 | 20.81 → 20.46 | 35.4 |
| C source | 7,882 | 0.98 / 1.00 | 20.53 → 20.10 | 25.9 |
| Periodic | 143 | 1.01 / 1.01 | 19.72 → 19.34 | 14.7 |
| Random bytes | 32,779 | 1.02 / 1.06 | 22.69 → 22.49 | 8.7 |

All capacities produced identical bytes on the measured blocks and passed zlib round trips. The one-slot version took materially longer on text and C source. The four-slot version showed no consistent encode speed gain. A fixed four-slot setting would yield exactly the same result. Peak working set includes a fresh Python process and other encoder buffers. The compression experiment covers four small blocks at five iterations with splitting disabled. It cannot establish a global default or universal byte identity.

An undefined-behavior trap found a misaligned word comparison in upstream Zopfli. The build applies a safe comparison to every variant, including the eight-slot reference. All published timings were rerun, and the tested output hashes still matched the [earlier reference](results/9950x3d/zopfli_before_fix.json).

## What to do with these results

1. **Use profiles to discover regularity.** The small empirical model rediscovered a stencil rule from output rows alone. When the rule is known, the same verifier can run without any offline training.
2. **Count the value of the information separately.** An edge scan and a recent-permutation cache remain serious alternatives. A stronger next test would compare a frozen policy, a short online sample and a tuned configuration with equal acquisition budgets on previously unseen families.
3. **Keep the acceptance criteria local.** A wrong permutation costs a fallback. A wrong queue window costs heap traffic. The exact answers remain protected by independent invariants. Fuzzing and byte checks supply evidence within the tested scope.
4. **Separate agent research from performance research.** This project was developed with the design brief visible. It cannot establish independent LLM discovery or quantify the marginal value of agent tokens. [Related work and the next experiment](docs/RELATED_WORK.md) outline a blinded comparison.
