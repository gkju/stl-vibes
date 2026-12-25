# Experimental protocol

## Experiment boundaries

Use [the driver](../tools/reproduce.py) to control the build, verify the input hashes and execute fresh single-threaded processes. Set one logical CPU per process. The reference sequence was 4, 20, 20, 4. CPU numbers do not have a portable meaning. [The topology probe](../lab/machine.py) uses the OS cache masks. Windows affinity support here targets a single 64-bit processor group.

The reference build used Windows 11 build 26320, CPython 3.13.17, NumPy 2.3.4, SciPy 1.16.3, MinGW-w64 GCC 13.2, CMake 3.29.2 and Ninja. Release kernels used `-O3 -DNDEBUG`, C++20 and no global AVX-512 flags. Only the small vector function has a target attribute. The benchmark does not change processor power settings. The scheduler, effective clock, sibling activity and cache state remain possible confounders. The 96 MiB and 32 MiB L3 groups identify two CCDs on the measured host. A difference is an observation about the chosen CPUs under these conditions.

The instrumented GCC build runs `lab/run.py --train-only` on all kernel policies, then rebuilds those DLLs with `-fprofile-use` in the same build tree. Missing or mismatched profiles fail the build. Both baseline and specialized entry points share one instrumented library. This profile includes the training policy mix and the graph trace code. GCC PGO was applied only to the C++ library. Training outputs are separate from timing rows. Each ordinary session refits the same semantic models from the training split and records the parameters in JSON. No fitting consumes test timing data. The [research log](../RESEARCH_LOG.md) records which hypotheses arose after a pilot.

## Common measurement and profiling layer

[Lab](../lab/measure.py) owns warmups, shuffling, clock reads, validation order, profile serialization and paired statistics. Acquisition is deliberately local to the operation. Record a complete permutation conditional on row width, append one integer per improving relaxation, or aggregate run counts inside the compressor. A shared event with fields for all three workloads would force needless traffic. The transferable interface is a *training observation, a frozen decision, an uninstrumented call and a correctness oracle*. The current layer is single-threaded. Intel PT, PTWRITE, hardware cache and branch counters, allocator interposition and a general-purpose STL wrapper have not been implemented.

Each session uses a distinct method-order seed, 72461 through 72464. For each workload and phase in the fixed order in the driver, shuffle a complete set of methods before each warmup and timed round. Prepare inputs, bind a kernel and allocate output buffers outside the timed interval. Disable Python GC around the call, read `perf_counter_ns`, run the job, then check the result after timing. Discard two complete warmup rounds. There is no outlier deletion or cache flush. Checks and copies can warm caches. Blocking randomizes the immediate predecessor, not all such effects.

A session records 3,186 calls, from 11 sparse cases × 2 phases × 12 variants, 5 graphs × 14 variants, and 4 compression cases × 5 entries, each repeated 9 times. The 11 sparse cases include the same dw8192 product under two training choices. Each decoder entry is a batch of 32 calls. Session summaries use medians, unscaled median absolute deviations and within-round time ratios. The combined CSV pools 18 paired observations per CPU, with linear-interpolated quartiles. A ratio of medians can differ. These observations repeatedly time a fixed input or three sources. They cannot provide a population confidence interval across graph families.

[QueryThreadCycleTime](https://learn.microsoft.com/en-us/windows/win32/api/realtimeapiset/nf-realtimeapiset-querythreadcycletime) brackets the wall timer and includes its overhead. Report these as OS thread-cycle counts only. Wall time is independently measured. Linux leaves the raw cycle count at zero and the summary field empty. IPC and misses were unavailable. For an exploratory Linux counter run, after building, use

```sh
perf stat -e cycles,instructions,branches,branch-misses,cache-misses -- python lab/run.py --cpu 4 --suite graph --out runs/perf-graph
```

This command measures **the whole process**, including oracles and I/O. It cannot attribute a counter difference to one algorithm. A per-kernel counter experiment needs scoped events or a dedicated replay driver.

## Sparse products

1. Generate a sorted five-point matrix by a Kronecker sum of two tridiagonals. Train on side 80. Evaluate on sides 128 and 320. Use a Kronecker product at side 192 for the nine-point shift. For the other shift, simultaneously permute the two axes of a 192² five-point matrix with NumPy seed 815 and re-sort the input.
2. Load SuiteSparse Matrix Market files, convert to float64 CSR, sum duplicates and sort input indices. Train the general model on 3elt². Evaluate fe_4elt2, cti, dw8192, bcsstk18 and thermal1. The exploratory model uses dw2048² for dw8192² and dw8192ᵀdw8192. Construct and convert the transpose before timing.
3. At training time, count the argsort permutation for every product row of length 2 through 32. Adopt the most frequent permutation when it occurs at least eight times and covers at least half the rows of that width. Resolve ties by first observation. Retain up to 33 × 32 int32 slots (4,224 bytes). Fitting time excludes making the product and includes the Python histogram and table construction.
4. Sort a fresh product copy in the sort-only phase. The `multiply_sort` phase calls the installed SciPy multiplication followed by `sort_indices()`. The product copy is excluded from the former. The combined phase includes construction of the result. Consumers that accept unsorted CSR can already omit this sorting step.
5. The benchmark process temporarily rebinds `scipy.sparse._compressed.csr_sort_indices` and restores it in a finally block. The C++ overload generated by [the build patch](../tools/patch_sources.py) runs the row policy before SciPy's original scratch-vector loop. Unsupported public dtypes are outside this harness. The C ABI trusts the underlying CSR structure, which is constructed and checked by the harness. It is not a public interface to untrusted memory. Do not share the Python binding between concurrent callers.

| Name | Operation |
|---|---|
| wheel | Installed SciPy sorter with its own extension binding |
| source | Original SciPy header function, local compiler and ctypes binding |
| insert | Insertion sort in private arrays up to width 16, with original fallback |
| stencil | One analytical width-13 pattern derived from reverse first encounters, same verifier as the best available vector dispatch |
| offline | Trained table and scalar verifier |
| avx512 | Same table with masked AVX-512F verification and application for widths up to 16. Scalar on larger widths. Omitted from timing on unsupported hosts |
| online | Per-call last permutation per width. Rebuild on every eligible miss |
| gated | Online policy with a pause of 32 occurrences of that width after four misses, counting the cold start |
| suffix _pgo | Same policy in the GCC profile-use build |

**Acceptance.** For each active width, range-check and deduplicate the offsets with a bitset before any indirect read. In-range uniqueness across n slots implies a bijection. Scalar and vector paths check strict increase. Masked loads only access active lanes and gather both payload halves before stores. Equal keys cause fallback to preserve the original implementation's unspecified tie ordering in the same build. All rejected paths leave the original pairs unchanged until an exact answer is available. The online version can sort a permutation on a miss before using SciPy's tie fallback. Validation checks the shape, row pointers, column indices and float payload **bits**. Deferred state resets between calls, including warmups.

## Dijkstra

Use a directed adjacency CSR with uint32 weights, int32 node IDs and uint64 distances. A settled vertex relaxes each outgoing arc once. Tentative paths use at most n edges, so the declared size bounds keep sums below the infinity sentinel. Equal priorities may be extracted in different orders, which can change the number of successful relaxations and the predecessor tree. The requested oracle is the full vector of distances. The benchmark does not promise stable tie order. Graph construction and allocation of the caller's distance buffer are outside timing. Resetting that buffer, allocating the queue and visiting all reachable nodes are inside.

The height graph has 147,456 nodes and 588,288 directed arcs. Train on tile N46E007 and test on N47E011. For the rare case, add 1,000,000 to floor(m/1000) distinct arcs using seeds 91 and 92. The scaled case multiplies test weights by 256 and keeps the original terrain model. The two road cases use the NY profile. Train a binary heap on source 0. For every test graph, rotate zero-based sources floor(n/7), floor(n/2) and floor(6n/7). New York tests different sources on a seen graph. Colorado tests transfer. The [first-source telemetry](../results/9950x3d/vcache-a/profiles.json) counts successful pushes excluding the initial source, stale pops, direct spills and peak pending entries. Adaptive migration is excluded from direct spill counts. An extra untimed fixed-64 pass reconstructs the adaptive prefix for its logged final width.

| Name | Policy |
|---|---|
| heap, four, radix | Standard binary priority queue, four-ary heap and monotone 65-bin radix heap |
| fixed64, fixed4096 | Window with no offline observations |
| max | Maximum stored weight in the current graph |
| edge99 | 99th percentile of stored arc weights in the current graph |
| profile | 99th percentile of the training heap's successful deltas, equal to weights of improving edges |
| adaptive | Start at 64. Refit once using the first 1,024 improvements, preserving all pending entries |
| heap_trace | Heap with an append-only uint32 event array plus counters. Timed to estimate collection overhead |

For the last three sizing statistics use the smallest power of two **strictly greater** than the statistic, clamped to [64, 262144]. Percentiles use the higher order statistic. The maximum policy can still spill above the cap. Stored-weight selection and offline fitting are measured separately from repeated queries. The online prefix and migration are charged to the query. `directory_bytes` counts four bytes per bucket plus the bitmap. It excludes pool capacity and heap storage.

**Exact minimum.** Let L be the last extracted key. Every ring entry belongs to [L, L+W). Distinct keys in this interval occupy distinct slots modulo W. A cyclic bitmap scan starting at L therefore returns the true least ring key. Compare it to the overflow heap minimum at each extraction, even after an old overflow entry moves inside the window. Removing the smaller value preserves the lower bound on remaining keys. Increasing L only increases the upper bound. Nonnegative relaxations preserve the lower bound on new keys. During refitting, drain the previous queue into a fresh one based at the actual last extracted distance. This reasoning requires monotone inserts. It would fail for a general queue accepting arbitrary decreases below L.

## Compression

Train on Zopfli's lz77.c and bytes [0, 16384) of the text. Evaluate bytes [16384, 49152), the first 32 KiB of deflate.c, a periodic string and seed-909 noise. Count how many distance runs would be needed for each cached match of length ≥ 3 before truncation. The selected capacity is the smallest of 1, 2, 4, 8 with at least 95% pooled coverage, defaulting to eight. This weights writes, not subsequent reads. One independent library per capacity avoids timed tracing. The profile decision is a label on the same capacity sweep. No separate learned kernel is implied.

Zlib-format Zopfli output, five iterations, no block splitting. Encoding includes copying bytes to Python and freeing native output. Check byte equality against the reference and exact zlib round trips after every call. Time one shared decoder per input because the streams are identical. Divide `decode32` time by 32 per decode. The short cache uses Zopfli's existing re-search path for insufficient sublengths. Tested equality provides no proof of identical streams on other inputs.

For this single-block experiment cache payload is (4 + 3s)n bytes for capacity s and n input bytes. [The separate memory probe](../lab/memory.py) measures process high-water marks before and after a single encoding. The report pools four fresh-process peaks per capacity, including Python. This is noisy and does not isolate native allocation size. Global peak memory in the session environment includes the full benchmark process and its oracles.

## Costs and limits

The release C++ DLL containing all policies was 221,124 bytes. The profile-use DLL was 218,787 bytes. Each uninstrumented codec DLL was 122,928 bytes. These are whole PE files including metadata and shared code. No marginal text-section, allocator count, energy or token measurements were made. `fit_ns`, `selection_ns`, `trace_ns`, model sizes and binary sizes remain available for other amortization assumptions. The deployment cost of a candidate over K uses is its one-time preparation cost plus K times its per-use cost. A useful crossover requires a positive per-call saving against the intended alternative.

The software backend has no dependencies on Intel tracing. A future tracing comparison should use the same event definitions and count both generation and decoding cost, trace loss, and timing distortion. Raw CSR permutations, query keys, rank sequences and reuse distances have different retention needs. The current artifacts retain histograms, selected models and counters instead of complete raw per-operation histories.
