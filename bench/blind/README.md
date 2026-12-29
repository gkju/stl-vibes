# Blind substitution study

How often does replacing the STL with this library speed up existing C++ software that is limited by the processor and spends real time in the STL, when nobody picks the programs by hand?

This page is the protocol. It was written on 28 December 2026, before any project was drawn, looked at, built or timed. Results go into files of their own. Every later change to the protocol is listed under [Changes](#changes) with its date and reason.

## Drawing the projects

**Frame.** Source packages of Ubuntu 26.04, `main` and `universe`, as released, that

1. are among the first 5,000 of Debian's popularity contest, ranked by installations of the source package,
2. are built for amd64, and
3. name `cmake` or `meson` in their build dependencies.

That is a list of what people have installed. 1,208 packages meet these conditions, listed with their versions in [`frame.csv`](frame.csv). Only their number was looked at.

**Order.** The packages are sorted by `sha256(seed + ":" + package name)`. The seed is the signature of round 35225212 of the public random beacon [drand quicknet](https://api.drand.sh/v2/beacons/quicknet/rounds/35225212). That round is published at 17:30 UTC on 28 December 2026, after this page.

**Conditions.** The packages are taken in that order. Those that meet all of these are candidates.

| | Condition | Decided by |
| --- | --- | --- |
| 1 | Not in [`exclude.txt`](exclude.txt): programs we have already worked with, and competing containers | `draw.py` |
| 2 | 5,000 to 500,000 lines of C++, and at least half of the project's code is C++. Bundled libraries don't count | `draw.py` |
| 3 | Its build files register tests of its own | `draw.py` |
| 4 | At most five candidates with the same upstream organisation | `draw.py` |
| 5 | It has a workload, see below | `draw.py` finds candidates, and a person or an agent decides from file names and documentation, not from the code |

[`draw.py`](draw.py) was tried on packages outside the frame. It writes one line for every package it visits, with the reason if it is passed over. Decisions on condition 5 are written down with their reason, ten at a time, before the next ten are looked at.

**A project has a workload if**

- **A.** its source contains a benchmark of the project itself, or else
- **B.** it installs a command-line program that reads files or parameters, computes something, and ends by itself. Its input must come with the source or be made by the project's own tools.

Either must run without a network, a display, special hardware, administrator rights or a person at the keyboard. Programs that only start other programs or change the system don't count.

## The filter

A faster set or sort cannot speed up a program that waits for the disk or never uses one. So each candidate's workload is profiled, in the order of the draw, and **the first 40 candidates that pass are the study**. If fewer than 40 of the frame pass, the draw goes on with the packages ranked 5,001 to 12,000 ([`extension.csv`](extension.csv), without the pilot), in the order of the same seed and under the same conditions. It stops at 40 projects or 200 candidates, whichever comes first, and the study is what passed by then. Results of the frame and of the extension are given separately.

**Only the unchanged program built with `std` is profiled.** Neither this library nor a switched build is used to decide, and no result of either is known at that point.

| | A candidate passes if | Measured as |
| --- | --- | --- |
| a | it does not wait | At least 90% of the wall time is processor time |
| b | it is not limited by the kernel, such as by reading and writing files | At most 25% of the processor time is spent in the kernel |
| c | it is not limited by memory bandwidth | It loads less than half as many bytes a second from memory as a loop that adds up an array of 1 GB |
| d | the STL matters | At least 10% of the cycles are spent in the STL parts below |
| e | at most two projects of one upstream organisation are in the study | |

- The original build for `x86-64-v3` is used, with `-g`, which does not change the code. Each program is pinned to one processor and runs once before it is measured, so that its files are in memory. A project with several programs is judged by the average over them.
- Up to four candidates are profiled at once, each on a core of its own, and builds may run on other cores meanwhile. That can only lower the share of time that a program is busy, and raise its share of the bandwidth, because the loop gets less. So a candidate that misses **a** that way, or loads more than a quarter of what the loop does, is profiled again on a machine that does nothing else, and only that profile counts.
- **c** counts the cache lines that enter the L2 from memory (`l2_fill_rsp_src.dram_io_near`; this machine has one memory node), so prefetched ones are included. The loop runs right before and after on the same processor and is counted in the same way, because the counter sees only about two thirds of the lines that the loop is known to load. A program that waits for single loads, as when it follows pointers through a large tree, is not limited by bandwidth and stays in.
- **d** counts samples whose stack contains `std::set`, `map`, `multiset`, `multimap`, their unordered versions, a sort or heap function, `priority_queue`, `nth_element`, or a search or sum over a range (`find`, `count`, `min_element`, `max_element`, `lower_bound`, `upper_bound`, `binary_search`, `accumulate`, `unique`, `reverse`). What these call, such as comparisons, hashes and allocations, is part of them. `vector`, `string` and algorithms that mostly call back into the program, such as `for_each` and `transform`, don't count. A share of 10% allows a program to become at most 1.11 times as fast.
- A candidate whose original does not build, needs packages that Ubuntu does not have, takes more than two hours of processor time to build, or has no workload that runs, cannot be profiled and does not pass.

**Everything that is filtered out is published** with its profile or the reason why there is none. How many candidates pass is a result of its own: it says how much software the main result speaks for.

**The skip rule of the extension.** Most of the first candidates turned out to use the STL hardly at all, and building them only to find that out takes hours. So a package of the extension is passed over without being built if its own C++ code, without tests, examples and benchmarks, names the STL parts of **d** fewer than 0.5 times in 1,000 lines (`stl_uses` in `draw.py`). A script decides, `drawn.csv` lists every package that is passed over with its number, and [`uses.csv`](uses.csv) shows what the rule would have done with the candidates of the frame, above all whether it would have lost one that passes.

**Two groups, two questions.** They are always reported apart and never pooled.

- *The frame*, 65 candidates without the skip rule, answers how much popular C++ software can gain. All 65 are counted and shown, and the share that passes the filter is given as prominently as the speedups.
- *The extension* only answers how much programs gain that lean on the STL. It says nothing about how common they are.

The measured STL share of every candidate is published, also where it is near zero.

**Check on the filter.** Of the profiled candidates that do not pass, the first two that fail a, b or c, and the first four that fail only d, are switched, tested and timed like the study, and reported next to it.

**Nobody leaves after the filter.** The projects of the study stay in the denominator of every share we report, whether or not they can be switched, pass their tests or get slower. There are no substitutes.

**The pilot** is the first three packages that meet the conditions among those ranked 5,001 to 7,000, ordered by `sha256("rehearsal" + package name)`. They are outside the frame, are used to get the scripts working, and appear in no result.

## The workload

It is fixed and committed for each candidate before that candidate is profiled, and is not changed afterwards. It is chosen on the unswitched build alone.

**A. Benchmarks.** All of the project's benchmark programs that run without arguments, or with those its documentation gives. If there are more than five, the first five by `sha256(seed + ":" + program name)`. Those that need something ruled out above are skipped.

- If the amount of work is fixed, the measure is the wall time.
- If the program repeats its work until enough time has passed, as Google Benchmark does, the measure is the geometric mean of the times it reports.

If a project's build files or documentation name a further option or target for its benchmarks, that is used too. If none of the benchmark programs can be built and run, but the project has a command-line program as described under B, that is used instead. A fixed amount of work that takes less than two seconds is repeated until it does.

**B. Command-line programs.** The first example in the manual page, or else in the README, that uses the program for its main purpose. The input is the largest file in the source tree that the program accepts for it, up to 100 MB. If this takes less than a second, the program runs on all such files in order of name, and the list is repeated until it takes two seconds.

If a run takes more than two minutes, a benchmark program is limited to its first cases up to that time, and a command takes the next smaller input. Programs run on one thread if they have an option for it. If no workload runs in the original, the candidate does not pass the filter.

A project with several programs gets one number, the geometric mean of their ratios.

## The builds

Each project is built from the source package of Ubuntu 26.04 at the version in the drawn list, with GCC 15 and the build system's release type, tests and benchmarks switched on and all else at the project's defaults. If that does not configure or compile, the options of the Ubuntu package are used, with its build system, the variables that hold its version, and all its build dependencies including those for documentation. There is no third attempt.

"Switched on" means: `BUILD_TESTING`, and every yes-or-no option of the build system whose name says that it builds or enables tests or benchmarks. Options that restrict the tests instead, or are for other systems, are left alone (`NOT_FEATURE` in `study.py`). A compiler wrapper adds the target, the language version, `-Wno-error`, and for switched sources the include path. Precompiled headers are off. All builds of a project get the same treatment.

Builds run without a network, in a root folder that holds Ubuntu's own packages. 

| Build | Source | Language |
| --- | --- | --- |
| original | unchanged | The project's own |
| C++20 | unchanged | C++20, or newer if the project asks for it |
| compliant | switched with the tool's option for types that keep all promises of the standard | the same |
| relaxed | switched with the tool's default, which uses a `fast` type where its checker finds that elements may move | the same |

Each is built and timed for `x86-64-v3` (AVX2) and for `znver5` (with AVX-512). The original is built only for `x86-64-v3`.

**The switch is made by our tool alone**, at one version for the whole study: tool and library are those of commit `3fd6f4712866f2e920a76f99bd1480c570e61f37`. Nobody edits a project's source or build files, accepts a container that the tool marks as doubtful, or changes the library because of what a project shows. If the tool or the library turns out to have a bug, the result stands. A later version may be reported next to it, not instead of it.

The steps are those of the command that we give to users, `tools/switch.py`: submodules and copies of test frameworks are left alone, and if the switched source does not build, the original comes back and the tool runs again without the changed files that have errors, up to three times, and at last with the compliant types only. How many projects build at the first attempt is reported as well.

## Outcomes

Each project of the study ends in the first of these that applies:

1. **Not C++20:** the unchanged source does not compile as C++20
2. **Tool failed:** the tool crashes, or takes more than an hour
3. **Does not build** after the switch, with the further attempts described above
4. **Tests fail** that pass in the C++20 build. Each test runs three times in both, and one that is not stable in the C++20 build is left out
5. **Nothing switched:** the tool finds no container or call to replace
6. **Slower**, **no clear change** or **faster**

The main result is the share of the study that ends as **faster** with the compliant types on `znver5`, with its 95% Wilson interval. Wherever it is stated, the filter is stated with it: "of N popular C++ packages that are limited by the processor and spend at least 10% of their time in STL containers, sorts and searches", together with the share of candidates that passed. The same table is given for the relaxed types and for `x86-64-v3`. Wherever a mean is given, the number of projects behind it is given too.

**The two targets are two results.** Most software is shipped for targets without AVX-512, so the shares and the mean for `x86-64-v3` stand next to those for `znver5` wherever either is given, in the interim report too. A switched build is only ever compared with the C++20 build with the same `-march`, both with the same flags. The two are never averaged together, and a project that has no usable switched program for one of them is missing only from the mean of that one. `znver5` stays the main result whichever of them is larger.

**The mean** is the geometric mean of the projects' speedups, where 1.10 means that the original takes 1.10 times as long. A project in which nothing was switched is the same program as before and counts as 1.00. Projects that end in outcome 1 to 4 have no usable switched program. They are left out of the mean, listed by name with the reason, and count as not faster in every share.

The output of a workload is compared between builds where it is the same in two runs of the original. A difference is reported, and counts as a failed test unless it is only the order of an unordered container.

## Timing

- The baseline is the C++20 build with the same target. The original is timed as well, to show what the language version alone does.
- At least 10 rounds. Each round runs every build once, in random order, from a fresh copy of the program and with an environment of random size, since the placement of code and stack alone can move a time by several percent.
- Runs count only on an otherwise quiet machine. The group of cores (this processor has 96 MB of L3 on one and 32 MB on the other), free memory and swap are recorded for each run, and builds are compared only within one group.
- The result is the median of the ratios within a round, with a 95% bootstrap interval. **Faster** means that the whole interval is above 1.02, **slower** that it is below 0.98. All else is **no clear change**.
- As a control, the C++20 build is also timed against a second copy of itself. The share of false "faster" and "slower" results there is reported.

Also reported for each build: peak memory, size of the project's programs and libraries without symbols, and processor time of the build.

## Interim report

`report.py DIR 10` writes it to `blind.json`, for the compliant types, with one set of results for `znver5` and one for `x86-64-v3`. The first 10 projects of the study, in the order in which they were drawn, are reported as soon as each of them has its outcome for both targets and all candidates drawn before the tenth have been profiled. If the 65 candidates have fewer than 10 that pass the filter, it is all that pass.

- It has every one of these projects, with its outcome and its time, whatever they are. None is left out, replaced or shown alone as an example of the study.
- It gives the shares with their intervals, the geometric mean of the ratios with the number of projects behind it, and how many projects have no time because they could not be switched. With 10 projects the interval is wide: 5 of 10 gives 24% to 76%.
- The study goes on to its full size whatever the interim report shows, and neither the rules nor the tool change because of it.

## Limits known in advance

- The filter favours programs that a faster STL can help. The main result says nothing about other software, for which the share of candidates that pass and the check are the evidence.
- Packages with CMake or Meson, tests and a workload are not all software. Projects without them, graphical programs and services are missing.
- The popularity contest counts installations, so libraries that others depend on weigh more than programs that people choose.
- One processor, one compiler and one standard library, libstdc++. The `x86-64-v3` builds run on the same Zen 5 processor, so they show what is left without AVX-512, not how an older processor would do.
- A project's benchmark is what its authors measure, which may not be what its users wait for.
- The agent that applies condition 5 knows many of these projects. The written reasons are there so that others can check them.

## Changes

- **28 December 2026, before the seed was published and any project was drawn:** the filter was added. The first version took the first 40 candidates as they came, whatever limits them. Many of those would have had nothing that a container or a sort could change, and the question is how much programs gain that can. The denominator therefore no longer has the projects whose original does not build. The pilot moved out of the frame.
- **28 December 2026, after the draw, with one package looked at:** decisions on condition 5 are made ten at a time instead of one at a time, to save time. Whether a package meets the condition does not depend on the others.
- **28 December 2026, after the draw and before anything was built or profiled:** the extension was added. The whole frame has been visited and has 65 candidates, so fewer than 40 may pass the filter.
- **28 December 2026, before anything was built or profiled:** [`workloads.json`](workloads.json) holds the workload of each candidate, written from file names, build files, usage texts and documentation. Three rules were added for it: options and targets that a project names for its benchmarks are used, a project whose benchmarks do not run falls back to its command-line program, and short benchmarks are repeated as short commands are. A Qt benchmark that reports failed checks in the original build is kept if it ends normally, and has to end with the same status in every other build. When the programs have been built, `study.py calibrate` finds them, picks the inputs by the rule above and writes `calibrated.json`. A command that turns out not to start may be corrected until the candidate is profiled, and such corrections are listed here.
- **28 December 2026, before anything was built, profiled or switched:** the tool got a command for users, `tools/switch.py`, which tries again when the switched source does not build. The study follows its steps, because they are what a user gets, and also reports the first attempt. FlatBuffers was switched while the tool was tested, so it was added to `exclude.txt`. It is not in the frame, only in the extension, which nobody has started to draw from. jsoncpp and yaml-cpp were used as well and are now listed there too. Both had been visited and are not candidates, because they have no benchmark and no command-line program.
- **29 December 2026, before anything was built, profiled or switched:** the version of the tool and the library was fixed. Later changes to either do not enter the study.
- **29 December 2026, during the pilot:** options with names like `BUILD_MINIMAL_TESTS` are no longer switched on, because in Qt they leave the benchmarks out. No candidate had been built.
- **29 December 2026, before any candidate was profiled, switched or timed:** the interim report and its size were added. At that point 23 of the 65 candidates had been tried in their original form, in drawn order, and it was known which of them build. Nothing had been timed or profiled, in the pilot either.
- **29 December 2026, before any candidate was profiled, switched or timed:** it is now written down how the mean treats projects without a usable switched program and projects in which nothing was switched. The threshold for "faster" is unchanged since the first version.
- **29 December 2026, before any candidate was profiled, switched or timed:** repairs after the first 23 candidates had been tried in their original form. The second attempt at a build now has the package's build system, version variables and documentation tools, without which the build files of apt, opencc, rnp, libsigc++-2.0 and libsigc++-3.0 stopped. `volk_profile`, which takes no arguments, was refused by a mistake in `study.py`. The command for qca2 was misspelled (`show certs` instead of `show cert`) and did not find the plugins of its own build. These six candidates and qca2 are tried again, the others are left as they are.
- **29 December 2026, before any candidate was profiled, switched or timed:** the benchmark of clucene-core only exists with the option `BUILD_CONTRIBS`, which was missing from its workload. It is tried again with it.
- **29 December 2026, before any candidate was profiled, switched or timed:** the interim report also gives the results for `x86-64-v3`, which it did not have before. Both targets were to be built and timed from the first version on. It is now written down that their means are reported separately and next to each other, and that `znver5` stays the main result. The draw, the order, the filter and the baseline are unchanged.
- **29 December 2026, before any candidate was profiled, switched or timed:** several candidates are profiled at once, to save time, with a second profile on a quiet machine where the first is not clear. The conditions of the filter are unchanged.
- **29 December 2026, before any candidate was profiled, switched or timed:** the benchmark of opencc is not built with the options of its Ubuntu package, the only ones that work. By the rule for this case its command-line program is used instead. That was missing from its workload.
- **29 December 2026, after 22 candidates had been profiled and before anything was switched or timed:** the profiles were thrown away and made again, because `stacks.py` had a mistake. It looked up the functions of every process with the addresses of the first one, so the STL was not recognised in workloads that start their program more than once. None of the 22 had passed. The start of `timer.py` itself was counted as well and no longer is.
- **29 December 2026, with 27 of the 65 candidates profiled, none of which passed, and before any package of the extension was looked at or anything was switched or timed:** the skip rule of the extension was added, with its threshold. Results of the frame and the extension are no longer pooled. The rules for the frame are unchanged. Its remaining candidates are built in the order of how much they use the STL instead of the drawn order, which changes nothing in the result because all of them are needed.
- **29 December 2026, stopped:** the study of random packages ends here, before anything was switched or timed. 31 of the 65 candidates had been tried and 23 could be profiled. One of them, avogadrolibs, spends at least 10% of its cycles in the STL parts of **d** (12.6%), and it does not pass because 57% of its processor time is in the kernel. So none passed the filter, and there was nothing to time. The other 34 were not tried. [`first-65.csv`](first-65.csv) has every candidate with its measured share. Three of the profiles were made beside other work only, without the second one on a quiet machine; their STL shares are 0.2% or less. The extension was given up as well, after 96 of its packages had been visited and none profiled.
