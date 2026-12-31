# New programs: the rule

Written on 31 December 2026, before any program below was picked, downloaded, built, profiled or timed. The published programs were chosen because they use the STL a lot, and the library was tuned on them. These are for the question what other software gains, and whether an allocator adds anything.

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
