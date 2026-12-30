# Established software in fields that lean on containers

The [first study](README.md) drew popular packages at random and found almost none that spend time in the STL. This one asks a different question: **how much does replacing the STL with this library change the run time of established C++ software in fields that lean on containers?** The fields were chosen because we expect them to use the STL a lot. So the result says nothing about C++ software in general, and has to be stated with that.

This page was written on 29 December 2026, before any project of the list was looked at, built, profiled or timed.

## The list

15 projects, chosen by [`fields.py`](fields.py) from the source packages of Ubuntu 26.04 (`main` and `universe`) that build for amd64 with CMake or Meson:

| Field | Projects | Which packages |
| --- | --- | --- |
| Solvers | 4 | A short description that names a solver, linear, integer or constraint programming, SAT, SMT, theorem proving or numerical optimisation |
| Graphics and geometry | 4 | A graphics, science, math or library package whose description names 3D, CAD, meshes, geometry, rendering, ray tracing or point clouds |
| Build tools | 3 | A development package whose description names a build system, linker, compiler, compiler cache, static analysis or code generator |
| Numeric and scientific | 4 | All other packages of the sections math and science |

Within a field, the packages come in the order of Debian's popularity contest, the most installed first. A package is taken if

1. it is not in [`exclude.txt`](exclude.txt), is not timed elsewhere in this repository, and was not profiled in the first study,
2. it has 5,000 to 500,000 lines of C++, and at least half of its code is C++,
3. its own code names the STL parts of the filter at least 0.5 times in 1,000 lines (`stl_uses` in `draw.py`),
4. it has a workload, see below. A person or an agent decides that from file names and documentation, and writes down the reason,
5. its original builds in the sandbox, in at most two hours of processor time.

If a package fails one of these, the next one of the field takes its place. Nothing else removes a project: once it is profiled it stays, whatever the profile, the switch or the timing shows. [`fields.csv`](fields.csv) lists every package that was visited, with the reason if it was passed over.

## The workload

It is written down and committed before the project is profiled, and not changed afterwards.

- A program does its main task, as in the first example of its manual that fits, on one thread if it has an option for it. The inputs are the three largest of those that come with the source and take at most 20 seconds, out of the twelve largest. Where the source has no input of real size, the project's own generator makes one. [`fields.json`](fields.json) holds the commands. A command that takes less than two seconds is repeated.
- A library runs its own benchmark programs, at most five, or else its largest example.

## What is measured

Each project is profiled as in the first study, on the unchanged build with `std`. **Every project that spends at least 10% of its cycles in the STL parts named there is switched, tested and timed.** The others are reported with their share and not timed, because replacing the STL could make them at most 1.11 times as fast. The conditions on the kernel, waiting and memory bandwidth are reported and remove nothing.

Builds, switching, outcomes, timing, the two targets `x86-64-v3` and `znver5` and the treatment of means are those of the [first study](README.md#the-builds), with one version of the tool and the library for all, that of commit `654f34942291961ceb1692a3c689a567dc7cb77cbe01c017391e95fef5b3058b`. Three programs are timed at once, each on a core of its own, but only where that does not change the time of `std`, see the changes below and [`batch.py`](batch.py). A project without tests of its own is checked by the output of its workload.

Every report gives the number of projects listed, how many reach 10%, all results including those that got slower or could not be switched, and says that the fields were chosen because they lean on containers.

## Changes

29 December 2026, before any project of the list was built or profiled: the limit for one input went from two minutes to 20 seconds, so that ten rounds of seven builds fit into a night, and the three largest inputs are used instead of up to three that a person picks.

29 December 2026, after one project (BamTools) had been profiled and before anything was switched or timed:

- The version of the tool and the library is a newer one than in the plan of the first study (`3fd6f4712866f2e920a76f99bd1480c570e61f37`). The tool took exponential time on some call chains, did not build some programs that use `std::visit`, and used too much memory. The library got quicker small maps and text keys meanwhile. None of that was done because of a project of this list.
- The limit for one input went from 20 to 10 seconds of processor time. BamTools' inputs were below that already.
- Timings of several programs at once are new. They were checked on 96 inputs of this repository's own benchmarks. With six programs at once, the speedups came out 1.2% too high on average, and as 1.97 instead of 1.61 for one program. With three at once they were right for programs that use little memory, but `std` itself took 16 to 30% longer for some large ones. Hence this rule:
  - Three programs run at once. For each program, target and group of cores (the 9950X3D has 96 MB of L3 for one half of its cores and 32 MB for the other), `std` also runs once alone.
  - If the median time of `std` beside other programs is within 5% of that, the timings count. Otherwise they are all left out, and the program is timed again with nothing beside it.
  - This looks at the times of `std` only, never at a speedup.
- The projects are built, switched and timed in the order of their lines of C++, the smallest first. If the time does not suffice for all, the rest follows later in the same order, and a report until then says how many are missing.

30 December 2026, before any project but BamTools was profiled and before anything was timed:

- The benchmark of llama.cpp cannot be built from the package, because the package leaves out what it measures. Two more were visited, and GetDP took its place.
- Some projects need an option to be built at all with this version of CMake, or did not build with the tests or benchmarks that the study turns on. [`fields.json`](fields.json) has these options. OpenSCAD only compiles as C++20 with `-fno-char8_t`, so all its builds have that.
- Netgen needed another folder in its environment, and Binaryen an input that is made without OpenSSL.
- To save time, all projects are built and switched before their profiles are known. Only those with at least 10% in the STL are timed.

30 December 2026, after 12 of the 15 projects had been profiled and before anything was timed: only three of those 12 (BamTools, Binaryen, Ceres) spend at least 10% of their cycles in the STL. So that more than a few projects are timed, **the list gets two more projects from every field**, the next ones by the same rule: CasADi (the only solver left, because the list of that field ends there), SolveSpace, SFCGAL, Qbs, LFortran, GATB-Core and vcflib. They and their workloads were chosen and written down before any of them was built or profiled. From here on a project is only switched after its profile has shown at least 10%.

- CasADi has no benchmark. Its larger examples need solvers that the package leaves out, or mostly run a compiler. Its largest that works without those is `chain_qp`.
- The benchmark of SolveSpace runs for a fixed time, so its command line program is timed instead, writing the meshes of test models.
- Every report shows the share of the STL for all projects, also those below 10%.
- MacroMoleculeBuilder came before vcflib, but needs a package that this release of Ubuntu does not have.

30 December 2026, before anything was timed: a run counted only if nothing at all was swapped meanwhile. A few pages of idle programs are swapped in every few seconds, so all blocks of the first try were left out for that. Now up to 1 MB is allowed.

30 December 2026, before SFCGAL and vcflib were built: SFCGAL asks for a library of Boost that consists of headers only since version 1.89, so a small CMake file stands for it. vcflib has to be told where a library is installed.

30 December 2026, after the first timings of BamTools: `bamtools sort` writes its temporary files beside its input. Three copies ran at once and overwrote each other's files, so some of them crashed, those with `std` included. All ten blocks of the sort were left out and are repeated. Every run now has a folder of inputs of its own.

30 December 2026, before mold was switched or timed: the switching tool now reads every file as the C++ standard that it is compiled as. CMake leaves that option out where the compiler wrapper already adds it, so the tool read mold as C++17, and 432 of its 552 files had errors. The projects switched before (BamTools, Ceres and Binaryen) were read without an error and stay as they are.

30 December 2026, before Binaryen was timed: where a project names its C++ standard, the tool reads it as that one, and as gnu++20 only where it names none, like mold. Clang rejects Binaryen as C++20 (187 of 271 files, because of `std::vector<wasm::Type>` with an incomplete type), although GCC compiles it. As C++17, its own standard, Clang read every file without an error. The relaxed switch of Binaryen is repeated for this reason. The two switches of libvcflib were read as gnu++20 without an error and stay as they are.

30 December 2026, before CasADi was profiled: CMake only builds its example `chain_qp` together with the solver qpOASES, which the package leaves out. The example takes the name of the solver as its argument, and runs here with CasADi's own `qrqp`. So that condition is taken out of the examples' `CMakeLists.txt`.

30 December 2026, later the same day, before Binaryen was timed or any relaxed build of it had finished: **this replaces the rule about the standard above.** Reading a program as an older standard than it is then compiled as is not safe, because the same code can mean something else there, and a container could get a fast type that it must not have. So the tool now reads every file as C++20 at least. Clang's errors with Binaryen come from one word: libstdc++ makes the destructor of `std::vector` `constexpr` in C++20. The tool reads a file with errors again without that word for vectors whose element type is not complete where they are first used. This is a later version of `tools/pointers` (0afb7bb with patches that are not merged yet). The library itself stays at 654f349.

- BamTools, Ceres and Binaryen, which were read as C++11 or C++17 before, are switched again by this tool. If the changes to their source are the same, the builds and timings stay. Otherwise the project is built and timed again, and the first timings are kept apart.
- mold and libvcflib were read as C++20 already. The files of mold with errors are assembly code.
- Binaryen's own tests now run for all its builds ([`binaryen_tests.sh`](binaryen_tests.sh)). They were left out at first because `ctest` finds none.

30 December 2026, after the first results: one more build of mold, outside the study. The tool switches containers, and calls of algorithms on plain numbers such as `std::sort(first, last)`. It leaves calls of `std::ranges` alone. A third of mold's cycles are in one call of `std::ranges::upper_bound` (`MergeableSection::get_fragment`). The call looks for a signed 64-bit key among unsigned 32-bit numbers, and our function at 654f349 leaves such a mix to `std`. A later version, 59db819, switches calls of `std::ranges` too and searches this mix with our own code. So mold is also switched by the tool of that version, to types that follow the standard, built with the library of that version, tested and timed against `std` on both targets. The result is reported whichever way it goes, but does not count for the shares and averages. BamTools spends 27% of its cycles in `std::stable_sort` of records, which our `stable_sort` hands to `std`, so there is nothing to change there.

30 December 2026, 14:40: **the study ends early, today at 16:00.** PCL, Qbs and SFCGAL, whose builds were not finished, are not profiled and not counted. This was decided for lack of time, before anything about these three was known. In the last hour, Binaryen is timed with the builds that are ready and tested, even if the relaxed ones are missing.

30 December 2026, 16:25, after the end: the run of `std` alone for Binaryen's `limit-segments` was still missing, and was made. `std` beside other programs took 5.7% longer than that on Zen 5, so its timings do not count, and there was no time to repeat them alone. [`FIELDS-REPORT.md`](FIELDS-REPORT.md) gives Binaryen's numbers as not confirmed, and `fields-outcomes.csv` as "to do".
