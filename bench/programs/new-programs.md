# New programs: the rule

Written on 31 December 2026, before any program below was picked, downloaded, built, profiled or timed. The published programs were chosen because they use the STL a lot, and the library was tuned on them. These are for the question what other software gains, and whether an allocator adds anything. The [results](#results) are at the end.

**Others chose the programs and their inputs.** The frame is the [Phoronix Test Suite](https://github.com/phoronix-test-suite/phoronix-test-suite) at commit `30d8c85fe95db91ac830f4cfebf80e1716983578`, a collection of real programs for comparing processors.

1. Of each test profile in `ob-cache/test-profiles/pts` the newest version. It stays if its status is Verified, its type is Processor, System or Memory, its licence is Free, it runs on Linux without a display, and its `install.sh` compiles something. That leaves 200.
2. They are taken in the order of `sha256(commit + ":" + name)`.
3. One is picked if
   - it was never used for this library: not in `bench/blind/exclude.txt`, `first-65.csv` or `fields.csv` of the branch `blind-study`, and not one of the 11 published ones,
   - what it times is one program that ends by itself, on the processor, without a network, a server or root,
   - it has 5,000 to 1,000,000 lines of C++, at least half of its code is C++, and it names `set`, `map`, their multi and unordered versions, sorts or heaps at least 0.5 times in 1,000 lines,
   - it needs at most 1 GB of downloads, and its unchanged source builds as C++20 with GCC 15 and what is installed here, in at most 20 minutes with 8 compilers.
4. **The first eight are the sample.** Every program that was passed over is listed with the reason. Nothing leaves the sample after it was picked, whatever its profile or time shows.

**Inputs** are the options of the test profile. If there are more than three, the first, the middle and the last. On one thread where the program can. An input that takes more than 20 seconds with `std` is replaced by the next option that doesn't, or by the program's own setting for less work, chosen with `std` alone.

**Switching** is done by `tools/drop-in` with `--unordered`, so nobody edits a program. If a program doesn't build that way, containers that the message names are kept in `std`. If it still doesn't build, that is its result. Its output has to be the same as with `std`.

**Versions** are those of `allocators.py`. `x86-64-v3`, the program's own release flags, at least seven rounds. "std again" against `std` shows the noise.

**The result** is the geometric mean over the inputs of a program, then over the programs, with all losses listed. Peak memory stands beside every time.

## Changes

31 December 2026, before anything was downloaded, built, profiled or timed, but after the order was seen: `fields.csv` also lists packages that were passed over for their size without ever being used, among them z3. Only those with the verdict "yes" count as used. So z3 can be picked.

Also on 31 December 2026, after the first builds and before any of these programs was timed with ours: Tungsten turned out not to build as C++20, which rule 3 asks for and which should have been tried before it was picked. So Palabos, the next in the order, takes its place. "Unchanged source" allows compiler flags: `-include cstdint` for stressapptest, Quicksilver and TNN, whose files forget that header, and `-Wno-template-body` for z3 and Palabos, which have mistakes in templates that are never used.

"The middle" of an even number of options is the later of the two. Work that was cut down with `std` alone:

| Program | Inputs |
| --- | --- |
| stressapptest | 64, 256 and 1024 MB, five seconds. 2 MB, the first option, is too little for it to start |
| Quicksilver | Its three problems with 100,000 particles and 10, 3 and 1 steps |
| oneDNN | One round for each problem instead of three seconds. The two recurrent ones take more than 20 seconds, so 3D inner products are the last input |
| HPCG | 32, 56 and 80 points in each direction, five seconds. Its three options take more than 20 seconds |
| JPEG XL | One repetition. Its JPEG inputs need libjpeg, which isn't installed, so only the PNG |
| Palabos | 100 and 400. It has no setting for less work and takes 40 seconds, so it gets three rounds |
| z3 | Its only two inputs, which take 33 and 88 seconds. There is no other option and no setting for less work |
| TNN | One, 10 and 30 rounds instead of 60 |

## The programs

Picked on 31 December 2026 from the first 80 of the order. "Uses" is the number of times that 1,000 lines name the STL parts. Nothing was profiled or timed before.

| Place | Program | Lines of C++ | Uses | |
| --: | --- | --: | --: | --- |
| 1 | toybrot | 22,770 | 1.36 | Passed over: needs SDL2 |
| 2 | **stressapptest** 1.0.9 | 10,305 | 1.26 | Runs for a given time, so its own rate is the measure |
| 3 | **Quicksilver** | 10,895 | 3.67 | |
| 15 | Tungsten | 47,502 | 1.73 | Passed over: isn't C++20, with `std` either. It takes `pointer` from `std::allocator`, which C++20 removed |
| 21 | **z3** 4.12.1 | 562,124 | 1.09 | |
| 29 | webp2 | 115,174 | 0.70 | Passed over: needs libjpeg |
| 31 | lczero | 51,610 | 1.53 | Passed over: needs Meson and a BLAS |
| 42 | **jpegxl** 0.10.1 | 152,669 | 0.54 | |
| 50 | **oneDNN** 3.8.1 | 908,986 | 1.01 | |
| 64 | open-porous-media | 121,166 | 1.71 | Passed over: needs Boost, DUNE, MPI and others |
| 66 | nekrs | 38,387 | 1.90 | Passed over: needs MPI |
| 69 | mnn | 1,685,937 | 0.58 | Passed over: more than 1,000,000 lines |
| 71 | **HPCG** 3.1 | 5,130 | 2.34 | Built without MPI. Runs for a given time, so its own rate is the measure |
| 72 | yafaray | 57,110 | 2.10 | Passed over: needs libxml2, FreeType and others |
| 79 | **TNN** 0.3.0 | 231,449 | 4.01 | |
| 80 | **Palabos** | 517,757 | 1.47 | Built without MPI |

All others up to place 80 are mostly not C++, have fewer than 5,000 lines, use the STL less than 0.5 times in 1,000 lines, need more than 1 GB, were used before, or could not be downloaded with the right checksum (srslte, build-mplayer, aircrack-ng).

## Results

**Our containers change nothing in these eight programs: 1.001x on average, and "std again" gives 1.000x.** Our allocators don't either. glibc's huge pages make four of them faster, with `std` as much as with ours. Measured on 31 December 2026 and 1 January 2027 on the PC and in the way that [allocators.md](allocators.md) describes, seven rounds, three for Palabos.

| | stressapptest | Quicksilver | HPCG | z3 | oneDNN | Palabos | JPEG XL | TNN | Mean of 8 | Mean of 6 | Peak memory |
| --- | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: |
| std again | 1.00x | 1.00x | 1.00x | 1.00x | 1.00x | 1.00x | 1.00x | 1.00x | 1.000x | 1.000x | 1.00 |
| std, pool | 1.00x | 1.00x | 1.00x |  |  | 1.00x | 1.00x | 1.00x |  | 1.001x | 1.01 |
| std, glibc huge pages | 1.00x | 1.01x | 1.00x | 1.24x | 1.73x | 1.13x | 1.07x | 1.00x | 1.127x | 1.032x | 1.04 |
| std, mimalloc | 1.00x | 0.95x | 1.01x | 1.12x | 1.02x | 1.00x | 1.02x | 0.99x | 1.011x | 0.994x | 1.04 |
| ours | 0.99x | 1.00x | 1.01x | 1.01x | 1.00x | 1.00x | 1.00x | 0.99x | 1.001x | 0.999x | 1.01 |
| ours, pool | 1.00x | 1.00x | 1.02x |  |  | 1.00x | 1.00x | 1.00x |  | 1.002x | 1.02 |
| ours, huge | 0.99x | 1.00x | 1.01x |  |  | 0.99x | 1.00x | 1.00x |  | 0.999x | 1.02 |
| ours, local | 0.98x | 1.00x | 1.00x |  |  | 1.00x | 1.00x | 1.00x |  | 0.998x | 1.02 |
| ours, glibc huge pages | 1.01x | 1.00x | 1.01x | 1.27x | 1.73x | 1.15x | 1.06x | 0.99x | 1.133x | 1.036x | 1.06 |
| ours, mimalloc | 0.99x | 0.95x | 1.01x | 1.12x | 1.01x | 1.00x | 1.02x | 1.00x | 1.010x | 0.993x | 1.05 |

- The mean of 6 leaves out z3 and oneDNN, which don't build with another allocator for their containers (below). Peak memory is relative to `std`, over the programs that have the version.
- **Why there is no gain:** the programs spend next to no time in sets and maps. `perf` finds less than 0.1% of the samples of `std` in functions of its sets, maps and hash tables, in all eight, for the first input of each. Code that the compiler inlined into the program isn't counted there, but the times say the same. The same count for fastBPE, with `std`, gives at least 14%. Rule 3 asks how often the source names these parts, and that says little about the time spent in them.
- **Losses with our containers:** stressapptest with 1024 MB is 3% slower, and 5% with `local_allocator`. Its rate moves by up to 6% from run to run with `std` alone, so this is probably noise. All other inputs are within 2% of `std`.
- **mimalloc** makes Quicksilver up to 7% slower, with `std` and with ours.
- **glibc's huge pages** save page faults. z3 also spends less time in its own code, probably because of fewer misses of the TLB: its time outside the kernel falls from 32 to 26 seconds. oneDNN has the largest gain, but that is its test tool, which fills large buffers and then runs each problem once. Of the 0.4 seconds of the 1D inner products, 0.04 are the computation itself. Without oneDNN the mean of `std` with huge pages is 1.06x.

**Outputs.** Our containers, with each allocator that builds, write the same as `std`: the answers of z3, the compressed file of JPEG XL, the output tensors of TNN (its models come without weights, so the values mean nothing), and every count of events of Quicksilver. HPCG passes its own tests and calls its results valid, and stressapptest finds no errors. Their other numbers depend on the time or the memory. oneDNN passes its comparison with its reference code, with `std` and with ours. Palabos prints only its speed, so there was nothing to compare.

**With another allocator z3 and oneDNN don't build.** `tools/drop-in --allocator` puts an alias template in the place of `std::unordered_map`. z3 specialises function templates that take one, and oneDNN passes one on as a template argument next to a pack. Neither works with an alias. Both build with our containers and the usual allocator.

| | std, seconds | std again | std, pool | std, glibc huge pages | std, mimalloc | ours | ours, pool | ours, huge | ours, local | ours, glibc huge pages | ours, mimalloc |
| --- | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: | --: |
| stressapptest 64 MB | rate | 1.00 | 1.00 | 0.99 | 1.00 | 1.00 | 1.00 | 0.99 | 1.00 | 1.03 | 1.00 |
| stressapptest 256 MB | rate | 1.00 | 1.00 | 1.00 | 1.00 | 1.01 | 1.00 | 1.00 | 1.00 | 1.00 | 1.00 |
| stressapptest 1024 MB | rate | 1.00 | 1.00 | 1.00 | 0.99 | 0.97 | 0.98 | 0.99 | 0.95 | 1.00 | 0.97 |
| Quicksilver CORAL2 P1 | 7.8 | 1.00 | 1.00 | 1.01 | 0.93 | 0.99 | 1.00 | 1.00 | 1.00 | 0.99 | 0.93 |
| Quicksilver CORAL2 P2 | 5.3 | 1.00 | 1.00 | 1.00 | 0.99 | 1.00 | 1.01 | 1.01 | 1.01 | 1.00 | 0.98 |
| Quicksilver CTS2 | 3.6 | 1.00 | 1.01 | 1.01 | 0.93 | 1.00 | 1.01 | 1.00 | 1.01 | 1.01 | 0.93 |
| HPCG 32^3 | rate | 1.00 | 1.00 | 1.03 | 1.00 | 1.02 | 1.02 | 1.02 | 1.00 | 1.03 | 1.00 |
| HPCG 56^3 | rate | 1.00 | 1.00 | 0.99 | 1.02 | 1.01 | 1.02 | 1.01 | 1.01 | 1.01 | 1.01 |
| HPCG 80^3 | rate | 0.99 | 1.01 | 0.98 | 1.01 | 1.00 | 1.00 | 0.99 | 1.00 | 0.99 | 1.00 |
| z3 1 | 32.9 | 0.99 |  | 1.25 | 1.17 | 1.02 |  |  |  | 1.28 | 1.18 |
| z3 2 | 88.4 | 1.01 |  | 1.24 | 1.07 | 1.00 |  |  |  | 1.25 | 1.07 |
| oneDNN conv shapes_auto | 0.5 | 1.00 |  | 2.88 | 1.01 | 1.01 |  |  |  | 2.70 | 1.01 |
| oneDNN ip shapes_1d | 0.4 | 1.01 |  | 1.37 | 1.03 | 1.02 |  |  |  | 1.36 | 1.02 |
| oneDNN ip shapes_3d | 1.2 | 0.99 |  | 1.31 | 1.00 | 0.99 |  |  |  | 1.42 | 0.99 |
| Palabos 100^3 | 37.2 | 1.00 | 1.00 | 1.04 | 0.99 | 1.00 | 0.99 | 0.99 | 1.00 | 1.05 | 1.00 |
| Palabos 400^3 | 43.4 | 1.01 | 1.00 | 1.22 | 1.01 | 1.00 | 1.00 | 1.00 | 1.00 | 1.26 | 1.00 |
| JPEG XL PNG -q 80 | 6.4 | 1.00 | 1.02 | 1.10 | 1.04 | 1.01 | 1.02 | 1.01 | 1.01 | 1.09 | 1.04 |
| JPEG XL PNG -q 90 | 6.6 | 1.01 | 0.99 | 1.07 | 1.02 | 0.99 | 1.00 | 0.99 | 0.99 | 1.07 | 1.02 |
| JPEG XL PNG -q 100 | 17.4 | 1.00 | 1.00 | 1.03 | 0.99 | 1.00 | 1.00 | 0.99 | 1.00 | 1.03 | 0.99 |
| TNN densenet | 5.3 | 1.00 | 1.00 | 1.00 | 0.97 | 0.99 | 1.00 | 1.01 | 1.00 | 0.99 | 1.00 |
| TNN squeezenet_v1.1 | 2.5 | 1.00 | 1.00 | 1.00 | 1.00 | 1.00 | 1.00 | 1.00 | 1.00 | 1.00 | 1.00 |
| TNN shufflenet_v2 | 1.6 | 1.00 | 1.00 | 1.00 | 1.01 | 0.99 | 0.99 | 1.00 | 1.00 | 0.99 | 1.00 |
