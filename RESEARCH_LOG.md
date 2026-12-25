# Research log

## 2026-12-25 · Design before timing

Neither named prototype was available in the workspace or targeted file searches. This is an independent replication of the **ideas**. The original source, terrain data, seeds, compiler flags and timing boundaries are unknown. Treat the quoted ratios as hypotheses. Do not pool unrelated datasets.

- **Sparse.** A stable traversal of a regular stencil can repeat the rank permutation even when column IDs change. Compare upstream SciPy, the same source with the same compiler, short-row insertion, an offline mode per width, vectorized verification and a last-permutation policy. Hold out grid size and stencil, renumber vertices, and try unstructured and structured matrices. Measure both sorting and multiplication followed by sorting. Require exact index and payload equality. A cheap rejection path matters under shift.
- **SSSP.** Changing the queue may account for the entire gain on bounded weights. Separate maximum-based sizing, a fixed small window, an insertion-quantile window and a radix heap. Use rare heavy edges to separate maximum stored weights from successful relaxations. Check every distance. Investigate both cache domains separately.
- **Compression.** The Zopfli sublength cache allocates three bytes per slot per position. Can a short cache cover the useful sublengths? Select capacity on training inputs and test on other byte distributions. Require equal compressed bytes and round trips. Record cache storage separately from process memory.
- **Common infrastructure.** Use a single-threaded, portable collection pass with domain events, a separate uninstrumented timing pass, paired randomized rounds, warmup and a shared summary format. Keep any offline decision fixed for test inputs. Record observations that fail to support the original hypotheses.

### Acquisition

Pinned NumPy 2.3.4, SciPy 1.16.3 and Zopfli 1.0.3. Direct SuiteSparse file host timed out. The collection's matrix links redirected to a working mirror. Original DIMACS endpoints returned HTTP 404, TLS errors or timeouts. Check public mirrors against the published graph sizes before timing.

## 2026-12-25 · Implementation and pilot

The two pinned NY copies agree on all 733,846 directed weighted arcs after sorting triples. Colorado's converted arrays pass count, ID and range checks. Only one Colorado copy was available. Both central 384² windows of the elevation tiles are void-free. The raw slope-derived edge p99 was 36 on the training tile and 35 on the test tile.

The first standalone build mixed SciPy's and Zopfli's identically named util.h files. Isolated the generated SciPy header and suppressed its unrelated NumPy extern instantiations. GCC 13.2 supports PGO on these MinGW DLLs. A redundant range check in the scalar verifier addresses a PGO object-size diagnostic. The initial local toolchain has no libasan. Use GCC's undefined-behavior trap mode and libstdc++ assertions here and retain the runtime sanitizer option on Linux.

An untimed-for-inference pilot (one call per method, no warmup) exercised every evaluation input then present. It showed that the installed wheel and the same upstream sorter built locally differ, so report both denominators. A training run on 3elt² produced **zero** deployable widths under the fixed rule. The grid model deployed only width 13. On the pilot, the one-entry online cache hit on 7,375 of 8,192 dw8192 rows and just 2 of 36,864 renumbered rows. The large difference motivated a separate family transfer test.

### Amendments after the pilot

- Add a real waveguide training matrix. Matrix Market payloads excluding comment lines are byte-identical between dw1024 and dw2048 (SHA-256 starts b72fbdd3) and between dw4096 and dw8192 (e7127f71). Exclude aliases. Fit only on dw2048² and evaluate dw8192² and its Gram product. Preserve the original 3elt → dw8192 test. The two dw8192² measurements reuse the same input. The family choice is exploratory.
- Scaling edge weights by 256 made the frozen terrain window too small. Add a one-time online refit using the first 1,024 successful relaxations and charge for moving every pending entry. The original implementation made the ring mask immutable, which prevented moving the rebuilt ring. Made the field assignable and added a queue test. Do not retune thresholds against pilot timings.
- Freeze the main run at 9 randomized complete blocks following two warmups per case in each of four processes. Order is logical CPUs 4, 20, 20, 4. Each graph block uses a common source across methods. Profile builds use grid80, 3elt, dw2048, the N46E007 patch and its perturbed version, and New York source zero. The test runs exclude these inputs except for other sources on New York. The aggregate is a within-machine description. Repeated timing blocks do not create independent datasets.

## 2026-12-25 · Correctness failure and rerun

The initial release build and compressed-stream comparisons passed. The trap build then failed on the repeating byte range 0..255, eight copies. An optimized stack trace pointed to the end of ZopfliFindLongestMatch. A separate -O0 trap build under GDB localized the fault to GetMatch in the vendored Zopfli lz77.c, line 304. It dereferenced a size_t pointer without alignment guarantees at scan offset 514. Replaced both word comparisons with fixed-length memcmp in the generated source and avoided forming a pointer before the input on very short tails. Applied the same edits to all capacities. The vendored source is preserved.

Discarded all pre-fix timings. The [four original compressor output hashes](results/9950x3d/zopfli_before_fix.json) match every corrected capacity on the measured inputs. Repeated the full four-process sequence. The replacement sessions started at 15:17:20 UTC and ended around 15:20:02 UTC. Their combined elapsed process time was 158.3 seconds including setup, oracles and telemetry. This excludes builds, acquisition, the pilot and debugging.

### Checks completed

- Release and trap CTest ran a targeted old-overflow case and seven sequences of 40,000 random queue operations with identity checks and full draining.
- Differential runs passed in release, profile-use and undefined-behavior trap builds for the C++ kernels. They covered 120 random CSR matrices, widths 2–32, malformed predictors, duplicate columns, arbitrary floating-point bits, empty input, three grid products and 204 graph instances, including a forced online rebuild. Release and trap builds also passed 31 compression cases across the four sizes and the tracer. The corrected trap encoder ran all four measurement blocks.
- All timed application outputs and warmups passed validation. The results audit reproduced 12,744 timing rows across the four sessions, their summaries, the cross-session CSV and the figure. GCC 13.2 was run in portable scalar and AVX-512 configurations. A separate clean scalar smoke run with PGO passed. The installed MinGW toolchain lacks the ASan runtime, so no ASan result is claimed.
- A second download of all 17 inputs reproduced the hashes. A SuiteSparse redirect initially rejected Python's default client with HTTP 403. The fetcher now identifies the client and can retry a transfer through curl. It checks the same immutable digest in either path.

## 2026-12-25 · Interpretation

**Sparse.** On the 320² grid the vector policy gave 3.21× and 2.76× vs the locally compiled SciPy source, on the 96 and 32 MiB L3 groups. The analytical and learned width-13 permutations are identical. The online version can recover a new stencil width, but an unguarded cache is expensive on irregular inputs. The waveguide-specific model also captured width 21. Its extra benefit over the analytical stencil is modest and needs a fresh test family.

**Graph.** Terrain training selected 64 instead of the test graph maximum rule's 256. The profile was about 2.77× and 2.30× faster than the binary heap. Direct ratios against the maximum rule were 0.99× and 0.95×. On Colorado and on the deliberately scaled terrain, transfer was harmful relative to either current-graph rule. Counting just successful insertions changed the observed weight distribution but did not justify its acquisition cost here.

**Compression.** The 95% rule selected four records. Cache storage fell by 384 KiB per 32 KiB block. The encoder showed no stable overall speedup. Two slots met only 85.7% of the training writes. More thorough testing should use larger blocks, natural binary data, different iteration counts and a read-weighted model.

### Costs and open questions

The lab has roughly 1,900 nonblank lines across the native implementations, Python driver, analysis, tests and tooling, excluding upstream sources and documents. The local release and PGO C++ library sizes were 221,124 and 218,787 bytes. Training fits from available products took 7.12 ms on grid80, 6.06 ms on 3elt and 2.46 ms on dw2048. The compressor training pass took about 16.6 ms. These are medians across the four processes. The individual session records preserve variability. A trustworthy token or human development-time ledger was unavailable.

Next, reserve a new set of structured matrices before fitting any more policies. Measure whether row ordering predicts more than the global width histogram by shuffling whole rows. Repeat the comparison under a specified budget for configuration and profile collection, with independent agent runs blinded to the preliminary optimization ideas. See [the report](REPORT.md) and [prior work](docs/RELATED_WORK.md).
