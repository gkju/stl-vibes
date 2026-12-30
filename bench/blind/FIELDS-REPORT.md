# Swapping the STL in 22 established C++ projects: results

30 December 2026. **This is not the complete study.** It was ended early, at 16:00 on its second day. 3 of the 22 projects were never profiled, and parts of others were not timed. All fields were chosen because we expect them to lean on containers, so nothing here says how C++ software in general would do.

## The result

- 19 projects were profiled. They spend 9.2% of their cycles in the STL on average. 6 spend at least 10%, 6 between 1% and 10%, and 7 less than 1%.
- 5 of the 6 with at least 10% were switched and timed. The sixth, CVC4, does not compile as C++20.
- **No project has a confirmed gain.** Binaryen looks 1.09 to 1.11 times as fast, because one of its three inputs runs about 1.3 times as fast. But its control run missed the limit that was set in advance, 5.7% instead of at most 5%, so this counts as not confirmed.
- The other four show no clear change: 0.98 to 1.01 times the speed of `std`. Within that, vcflib was about 2% slower on x86-64-v3 with both kinds of types, and so was Ceres with the relaxed types.
- No switch broke a test that `std` passes, and every output was the same. The programs grew, by 4% (mold) to 115% (vcflib).

| Project | Types | Zen 5 (95% interval) | x86-64-v3 (95% interval) | Program size, Zen 5 |
| --- | --- | --- | --- | --- |
| Binaryen, **not confirmed** | standard | 1.114 (1.107 to 1.138) | 1.087 (1.076 to 1.098) | 1.24x |
| mold | standard | 1.007 (1.000 to 1.013) | 0.995 (0.984 to 1.004) | 1.04x |
| | relaxed | 1.001 (0.995 to 1.003) | 1.003 (0.990 to 1.008) | 1.05x |
| vcflib | standard | 1.002 (0.991 to 1.018) | 0.980 (0.971 to 0.989) | 2.08x |
| | relaxed | 1.004 (0.987 to 1.021) | 0.976 (0.965 to 0.981) | 2.15x |
| Ceres | standard | 0.990 (0.969 to 1.004) | 0.992 (0.975 to 1.001) | 1.11x |
| | relaxed | 1.004 (0.989 to 1.014) | 0.977 (0.972 to 0.983) | 1.07x |
| BamTools | standard | 0.986 (0.974 to 0.992) | 0.990 (0.982 to 0.997) | 1.44x |
| | relaxed | 0.986 (0.981 to 0.993) | 1.005 (0.991 to 1.010) | 1.51x |

Above 1 is faster than `std` with the same flags. "Standard" types keep all guarantees of the STL. "Relaxed" ones are used where the tool shows that the program does not need stable addresses. A result counts as faster only if the whole interval is above 1.02, and as slower only if it is all below 0.98.

**Binaryen in detail.** The gain comes from `limit-segments`, a module with very many small parts: 1.31 times as fast on Zen 5 (1.29 to 1.36) and 1.28 on v3 (1.26 to 1.31). It fills one large hash set of texts, and `std` spends much of that on dividing by the table size and on growing the table. The other inputs: `inlining-optimizing` 1.04 on Zen 5 and 1.00 on v3, the generated module 1.02 and 1.01. The three programs were timed beside each other, which only counts if `std` takes within 5% of its time alone. For `limit-segments` on Zen 5 it took 5.7% longer than in the first run alone, and 2.7% longer than in two more. On v3 all three were within 2.2%. `std` and ours ran in the same rounds, so a gain of 28 to 31% is unlikely to come from that, but the rule asks for ten new rounds alone, and there was no time left for them.

## All projects

"Our tool can change" is the part of the STL time that sits in calls which the tool replaced at that version (654f349): sets, maps, and algorithms on plain numbers.

| Project, version | STL share | Hottest STL calls | Our tool can change | Result, and why | What to try next (ideas, not tested) |
| --- | --- | --- | --- | --- | --- |
| mold 2.40.4 | 33% | One `std::ranges::upper_bound` in `MergeableSection::get_fragment`: 33% | 0.1% | No change. The tool left `std::ranges` alone, and the library left a signed key among unsigned numbers to `std` | The version in PR 122 handles both. It was prepared here but not timed. The largest single hot spot of all, so the best next step |
| CVC4 1.8 | 30% | Hash tables 28%, spread over many places: `NodeManager::poolLookup` 4% (pointers as keys), `InsertHashMap::find` 3% | All, if it compiled | Not timed: uses members of `std::allocator` that C++20 removed | cvc5, its successor, if it compiles as C++20 |
| BamTools 2.5.3 | 30% | `std::stable_sort` of whole records: 27%. `std::map::find` with text keys: 2% | 3% | No change. Our `stable_sort` hands records to `std` | Sort keys with positions, then move each record once |
| Binaryen 120 | 26% | `IString::interned`, a hash set of texts: 9% on average, 26% in one input. Then maps from names and pointers | 26% | 1.09 to 1.11 times as fast, **not confirmed**, see above | Time it again, alone. Then finish the relaxed version: 157 containers got fast types |
| Ceres 2.2.0 | 13% | `unordered_map::find` with `int64_t` keys: 3%. `std::map` from pointers: 2%. `std::sort`: 2.5% | About 11% | No change. The time is spread over many small uses, and the program is partly limited by memory (40% of the bandwidth) | A larger problem file. This one is small |
| vcflib 1.0.12 | 13% | `std::map<string, map<string, ...>>` in `Variant::parse`: 7.5%, and in filter expressions: 4% | 13% | No change, 2% slower on v3. The maps are tiny | Fast small maps with text keys, see below |
| GATB-Core 1.4.2 | 9.5% | `std::sort` of pairs of two 64-bit numbers with an own comparison: 8% | Not checked | Not timed, below 10% | Sorting pairs by one member. Close to the limit, so worth a look |
| SolveSpace 3.1 | 4.3% | `std::lower_bound` over indices, comparing what they point to: 3% | Not checked | Not timed | Keep the keys beside the indices |
| OpenSCAD 2021.01 | 4.1% | `std::nth_element` in CGAL 0.8%, `multimap::insert` 0.4% | Not checked | Not timed | Nothing, too spread out |
| LFortran 0.60.0 | 4.1% | Building and destroying `std::map`s for each file: 1.2% | Not checked | Not timed | Cheap construction of small constant maps |
| CasADi 3.7.0 | 3.6% | Building constant maps and sets at the start: 1.5% | Not checked | Not timed | The same |
| CryptoMiniSat 5.11.21 | 1.4% | `std::sort` with own comparisons | Not checked | Not timed | Nothing |
| LDC 1.41.0, Lib2geom 1.4, Netgen 6.2.2601, toulbar2 1.2.1, GetDP 3.5.0, PROJ 9.7.1, primesieve 12.12 | 0.5% or less | Nothing notable | – | Not timed | Nothing. They use their own containers or do arithmetic |
| PCL 1.15.1, Qbs 3.1.2, SFCGAL 2.2.0 | Unknown | – | – | **Not finished**: builds incomplete when the study ended | Profile them first |

**vcflib in detail**, because it is a common pattern: the larger input has 21,058 records with 47 samples each. The program does `samples[name][field]` 235 times per record. The outer map has 47 names, most of 35 characters, the inner ones 5 short names. After the first record every key is found. A second map, `info[key]`, is cleared for each record and gets about 16 new keys of about 6 characters.

## What the 19 projects have in common

The share is the average over all 19 profiled projects, each counting the same.

| Part of the STL | Average share | Projects with at least 0.1% | With at least 1% | Where most of it is |
| --- | --- | --- | --- | --- |
| Hash tables | 3.0% | 7 | 4 | CVC4 28%, Binaryen 20%, Ceres 4%, OpenSCAD 2% |
| Sorting | 2.1% | 8 | 4 | BamTools 27%, GATB-Core 8%, Ceres 3%, CryptoMiniSat 1% |
| Ordered sets and maps | 2.1% | **13** | **8** | vcflib 13%, Ceres 7%, Binaryen 6%, LFortran 3%, BamTools 3%, CasADi 2%, CVC4 2%, OpenSCAD 1% |
| Searches in ranges | 2.0% | 7 | 2 | mold 33%, SolveSpace 3% |
| Heaps | 0.05% | 1 | 0 | GATB-Core 0.8% |

| Hot call | Projects where a program spends at least 0.1% in it | Keys and elements, read from the source |
| --- | --- | --- |
| `unordered_map::find`, `operator[]`, `unordered_set::find` | 6 | Pointers (CVC4), `int64_t` (Ceres), interned names, which are pointers too (Binaryen) |
| `unordered_set::insert` with growth | 1 | Views of text with an own hash function (Binaryen). A large part is the division by the table size and rehashing |
| `map::find`, `map::operator[]` | **10** | Short text (vcflib, BamTools), pointers (Ceres, Binaryen) |
| Constructing, clearing and destroying sets and maps | 7 | Small ones, often constant: text or enums (LFortran, CasADi), effects of an expression (Binaryen) |
| `sort`, `stable_sort`, `nth_element` | 7 | Mostly records, pairs and indices **with an own comparison**, rarely plain numbers |
| `lower_bound`, `upper_bound` | 4 | `u32` with a signed 64-bit key (mold), indices with an own comparison (SolveSpace) |

So the parts that many projects share are **ordered maps, small ones above all**, then hash tables with pointers as keys, and sorts with an own comparison. Building and destroying small maps is hot in as many projects as sorting is. The profiles don't contain the sizes of containers, only vcflib was looked at by hand. The list of calls has the five hottest of each program, so small ones are missing.

## How it was measured

- **Machine:** Ryzen 9 9950X3D, 45 GB for Ubuntu under WSL 2, GCC 15.2.0. `std` is libstdc++ with the same flags, as C++20. Targets `x86-64-v3` and `znver5`, never averaged together.
- **Timing:** 10 rounds. In a round, all builds of a project run one after another in random order on the same core. The number is the median ratio per program, and the geometric mean over a project's programs. The interval is from resampling rounds.
- Three programs ran at once only where `std` then took within 5% of its time alone. mold and Ceres failed that and were timed alone. Binaryen failed it at the very end.
- **Control:** `std` against a second copy of `std` came out at 0.99 to 1.01 every time.
- **Tests:** three runs of each project's own tests before and after. Ceres 175 of 175, mold 419 of 420, Binaryen 568 of 583, vcflib 3 of 9, BamTools 2 of 2. The failing ones fail with `std` too.

**How far to trust it.** The timings themselves are good to about 1 to 2%. The choice of projects is less certain: five timed projects are too few for a success rate or an average, each has one to three inputs, and they come with the project, so they are small. The list was extended once, by seven projects, because few reached 10%. That was decided before the seven were built or profiled. Everything ran on one machine.

## How to repeat it

Everything is on the branch `blind-study` in `bench/blind`. `FIELDS.md` has the rule and every change with its reason, `fields.csv` every package that was looked at, `fields-hot.csv` all profiles as text, `fields-outcomes.csv` the results and `fields-times/` the raw timings.

**The rule:** source packages of Ubuntu 26.04 that build with CMake or Meson, in four fields (solvers, graphics and geometry, build tools, numeric and scientific), in the order of Debian's popularity contest. A package is taken if it has 5,000 to 500,000 lines of C++, uses the STL at least 0.5 times in 1,000 lines, has a workload, and builds. All with at least 10% in the STL are switched and timed, whatever comes out.

```
cd bench/blind
python3 study.py root WORK                      # a root folder for the sandbox, nothing is installed
python3 study.py tool WORK REPOSITORY COMMIT    # the switching tool and the library
python3 study.py candidate WORK binaryen        # unpacks dependencies, builds the original
python3 study.py profile WORK binaryen
python3 study.py baseline WORK binaryen         # as C++20, with tests
python3 study.py switch WORK binaryen           # both kinds of types, builds and tests
python3 study.py time WORK binaryen
python3 report.py WORK fields
```

`pool.py WORK HH:MM` and `batch.py WORK HH:MM 3` do the same for all projects until that time.

**On an Intel laptop,** change three things first. `TARGETS` in `study.py` names `znver5`. `LINES` there is an AMD counter for memory traffic. `cache_group` expects the two halves of a 9950X3D.

The workloads, all on one thread (complete in `calibrated.json`):

| Project | Command |
| --- | --- |
| mold | `mold --no-threads --no-fork @link -o out`, linking itself |
| CVC4 | `cvc4 F` for `bmc-ibm-1`, `bmc-ibm-5` and `friedman_n6_i4` in `test/regress/regress3` |
| BamTools | `bamtools sort -in big.bam -out out.bam` and `bamtools filter -mapQuality ">=30" -in big.bam -out out.bam` |
| Binaryen | `wasm-opt -O3 --all-features F -o out.wasm` for `test/passes/limit-segments_disable-bulk-memory.wast`, `test/lit/passes/inlining-optimizing_optimize-level=3.wast` and a generated module, with `BINARYEN_CORES=1` |
| Ceres | `bundle_adjuster --input=data/problem-16-22106-pre.txt --num_threads=1` |
| vcflib | `vcffilter -f "DP > 10" F` for `samples/scaffold612.vcf` and `samples/sample.vcf` |
| GATB-Core | `dbgh5 -in F -out graph -nb-cores 1` for `reads1.fa`, `reads2.fa` and `reads3.fa.gz` in `test/db` |

## Not finished

- **Binaryen's ten rounds alone**, which the rule asks for, see above.
- **PCL, Qbs, SFCGAL:** neither built completely nor profiled. This was decided for lack of time, before anything about them was known.
- **Binaryen with relaxed types:** switched, but its build was not finished, so it is neither tested nor timed.
- **mold with `std::ranges` switched:** prepared for the version in PR 122, not built.
