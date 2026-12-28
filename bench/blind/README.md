# Blind substitution study

How often does replacing the STL with this library speed up ordinary C++ software, when nobody picks programs that suit us?

This page is the protocol. It was written on 28 December 2026, before any project was drawn, looked at, built or timed. Results go into files of their own. Every later change to the protocol is listed under [Changes](#changes) with its date and reason.

## Drawing the projects

**Frame.** Source packages of Ubuntu 26.04, `main` and `universe`, as released, that

1. are among the first 5,000 of Debian's popularity contest, ranked by installations of the source package,
2. are built for amd64, and
3. name `cmake` or `meson` in their build dependencies.

That is a list of what people have installed. 1,208 packages meet these conditions, listed with their versions in [`frame.csv`](frame.csv). Only their number was looked at.

**Order.** The packages are sorted by `sha256(seed + ":" + package name)`. The seed is the signature of round 35225212 of the public random beacon [drand quicknet](https://api.drand.sh/v2/beacons/quicknet/rounds/35225212). That round is published at 17:30 UTC on 28 December 2026, after this page.

**Conditions.** The packages are taken in that order, and the first 40 that meet all of these are the study. None of them mentions containers, sorting or an expected gain.

| | Condition | Decided by |
| --- | --- | --- |
| 1 | Not in [`exclude.txt`](exclude.txt): programs we have already worked with, and competing containers | `draw.py` |
| 2 | 5,000 to 500,000 lines of C++, and at least half of the project's code is C++. Bundled libraries don't count | `draw.py` |
| 3 | Its build files register tests of its own | `draw.py` |
| 4 | At most two projects with the same upstream organisation | `draw.py` |
| 5 | It has a workload, see below | `draw.py` finds candidates, and a person or an agent decides from file names and documentation, not from the code |

[`draw.py`](draw.py) was tried on packages outside the frame. It writes one line for every package it visits, with the reason if it is passed over. Decisions on condition 5 are written down with their reason before the next package is looked at.

**A project has a workload if**

- **A.** its source contains a benchmark of the project itself, or else
- **B.** it installs a command-line program that reads files or parameters, computes something, and ends by itself. Its input must come with the source or be made by the project's own tools.

Either must run without a network, a display, special hardware, administrator rights or a person at the keyboard. Programs that only start other programs or change the system don't count.

**Nobody leaves.** The 40 stay in the denominator of every share we report, whether or not they build, use the STL, can be switched, pass their tests or get slower. There are no substitutes.

The next three packages that meet the conditions after the 40th are the pilot. They are used to get the scripts working and appear in no result.

## The workload

It is fixed and committed for each project before that project is switched, profiled or timed in a switched build. It is chosen on the unswitched build alone.

**A. Benchmarks.** All of the project's benchmark programs that run without arguments, or with those its documentation gives. If there are more than five, the first five by `sha256(seed + ":" + program name)`. Those that need something ruled out above are skipped.

- If the amount of work is fixed, the measure is the wall time.
- If the program repeats its work until enough time has passed, as Google Benchmark does, the measure is the geometric mean of the times it reports.

**B. Command-line programs.** The first example in the manual page, or else in the README, that uses the program for its main purpose. The input is the largest file in the source tree that the program accepts for it, up to 100 MB. If this takes less than a second, the program runs on all such files in order of name, and the list is repeated until it takes two seconds.

If a run takes more than two minutes, a benchmark program is limited to its first cases up to that time, and a command takes the next smaller input. Programs run on one thread if they have an option for it. If no workload runs in the original, the project has "no working workload" and stays in the list.

A project with several programs gets one number, the geometric mean of their ratios.

## The builds

Each project is built from the source package of Ubuntu 26.04 at the version in the drawn list, with GCC 15 and the build system's release type, tests and benchmarks switched on and all else at the project's defaults. If that does not configure or compile, the options of the Ubuntu package are used. There is no third attempt.

"Switched on" means: `BUILD_TESTING`, and every yes-or-no option of the build system whose name says that it builds or enables tests or benchmarks. A compiler wrapper adds the target, the language version, `-Wno-error`, and for switched sources the include path. Precompiled headers are off. All builds of a project get the same treatment.

Builds run without a network, in a root folder that holds Ubuntu's own packages. A project whose build dependencies are not in Ubuntu "needs packages". One that takes more than two hours of processor time is "too large".

| Build | Source | Language |
| --- | --- | --- |
| original | unchanged | The project's own |
| C++20 | unchanged | C++20, or newer if the project asks for it |
| compliant | switched with the tool's option for types that keep all promises of the standard | the same |
| relaxed | switched with the tool's default, which uses a `fast` type where its checker finds that elements may move | the same |

Each is built for `x86-64-v3` (AVX2) and for `znver5` (with AVX-512). The original is built only for `x86-64-v3`.

**The switch is made by our tool alone**, at one version for the whole study, named here before the full run. Nobody edits a project's source or build files, accepts a container that the tool marks as doubtful, or changes the library because of what a project shows. If the tool or the library turns out to have a bug, the result stands. A later version may be reported next to it, not instead of it.

## Outcomes

Each project ends in the first of these that applies:

1. **Not usable:** the original does not build, needs packages, or is too large
2. **Not C++20:** the unchanged source does not compile as C++20
3. **Tool failed:** the tool crashes, or takes more than an hour
4. **Does not build** after the switch
5. **Tests fail** that pass in the C++20 build. Each test runs three times in both, and one that is not stable in the C++20 build is left out
6. **Nothing switched:** the tool finds no container or call to replace
7. **No working workload**
8. **Slower**, **no clear change** or **faster**

The main result is the share of the 40 that ends as **faster** with the compliant types on `znver5`, with its 95% Wilson interval. The same table is given for the relaxed types and for `x86-64-v3`. Wherever a mean is given, the number of projects behind it is given too.

The output of a workload is compared between builds where it is the same in two runs of the original. A difference is reported, and counts as a failed test unless it is only the order of an unordered container.

## Timing

- The baseline is the C++20 build with the same target. The original is timed as well, to show what the language version alone does.
- At least 10 rounds. Each round runs every build once, in random order, from a fresh copy of the program and with an environment of random size, since the placement of code and stack alone can move a time by several percent.
- Runs count only on an otherwise quiet machine. The group of cores (this processor has 96 MB of L3 on one and 32 MB on the other), free memory and swap are recorded for each run, and builds are compared only within one group.
- The result is the median of the ratios within a round, with a 95% bootstrap interval. **Faster** means that the whole interval is above 1.02, **slower** that it is below 0.98. All else is **no clear change**.
- As a control, the C++20 build is also timed against a second copy of itself. The share of false "faster" and "slower" results there is reported.

Also reported for each build: peak memory, size of the project's programs and libraries without symbols, and processor time of the build.

## Limits known in advance

- Packages with CMake or Meson, tests and a workload are not all software. Projects without them, graphical programs and services are missing.
- The popularity contest counts installations, so libraries that others depend on weigh more than programs that people choose.
- One processor, one compiler and one standard library, libstdc++.
- A project's benchmark is what its authors measure, which may not be what its users wait for.
- The agent that applies condition 5 knows many of these projects. The written reasons are there so that others can check them.

## Changes

None yet.
