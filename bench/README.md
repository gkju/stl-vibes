# How we measure

These are the rules and conditions behind the averages in the [README](../README.md#results). Each folder here has the benchmarks of one component, with its own page.

**How the 11 projects were picked.** This isn't a random sample of C++ software. We looked for programs that we could make faster, so fields that use the STL heavily are overrepresented, and typical software gains less than these averages.

1. We listed 18 projects from different fields, at most three from each, and fixed the list and the inputs before we profiled or timed anything.
2. We profiled each one with `std`, and took the eight that spent the largest share of their time in containers and sorts, 18 to 77%. HiGHS had 54% on one input and 9% or less on the others. It came later, because it needs a `multimap` that we didn't have yet.
3. We added Clipper2 and Cppcheck, which spend less than 10% there, to see if switching does harm.

Seven were not timed for the averages: Ninja, JSON for Modern C++, ns-3 and QuadriFlow came after the first eight, with 10 to 15%, and Infomap, CDT and ZPAQ spend less than 10%.

Our headline numbers follow these rules:

- **Hash containers are always the ones that keep the guarantees of `std`.** Real programs use those guarantees. An LRU cache, for example, keeps pointers to its elements.
- **Ordered containers use the best of the three versions** for each program, because a relaxed one isn't always faster.
- **An ordered container stays ordered.** Where a program never uses the order, a hash table can be faster, but swapping one in would compare two different things. No headline number does that.
- **An ordered container is relaxed only where the code allows it.** A [checker](../tools/README.md) built on Clang reads the program and looks for pointers, references and iterators that are used after a change. We use a relaxed type only where it finds none, and only if the program's output stays the same. The checker can miss a use, for example in code that it doesn't read, so it is strong evidence but not a proof.
- **Chosen on one input, timed on another.** The choice is made on training inputs, and stays fixed when we time.
- **Both averages.** Next to the headline number we give the average with only the types that keep the guarantees of `std`.
- **The [one command](../README.md#speed-up-a-whole-project) is not what the table shows.** It also picks relaxed hash tables where it finds them safe. On inputs of bedtools, HiGHS and Ninja, timed separately with one link order, it ran between 0.96× (`bedtools merge`) and 1.80× (`large-int-bounds` of HiGHS).

| Speed relative to `std`, higher is better | 11 real programs | 23 classic programs |
| --- | --: | --: |
| Only versions that keep the guarantees of `std` | 1.11× | 1.79× |
| Best version of the ordered containers for each program, hash containers that keep the guarantees of `std` | 1.11× | 1.83× |

The real programs are open-source ones such as Assimp and HiGHS, timed as a whole. [What their average rests on, and how to repeat it](programs/README.md). The [classic programs](classic/README.md) are short textbook ones that spend most of their time in containers and sorts, so they gain more. They range from 0.99× to 5.22×. Without the two that gain most, their averages are 1.63× and 1.67×.

For the real programs the two rows are the same, because in this run all 11 use the versions that keep the guarantees of `std`.

- **The median project gains 1.05×.** The three best, fastBPE, SymEngine and Assimp, carry the average. Without them it is 1.05×.
- **One input of HiGHS stands out.** `large-int-bounds` has only 25 variables, and spends most of its instructions in one loop over a `std::multimap`. Without it HiGHS is at 1.02×, and the average of all projects at 1.10×. It stays in, because we fixed the inputs before we timed them.

<details>
<summary>Each real program, and how we timed them</summary>

With only the versions that keep the guarantees of `std`:

| Program | Speed relative to `std` | Lowest and highest input |
| --- | --: | --: |
| fastBPE | 1.46× | 1.43× to 1.49× |
| SymEngine | 1.25× | 0.96× to 1.50× |
| Assimp | 1.21× | 1.21× to 1.22× |
| HiGHS | 1.14× | 1.00× to 1.80× |
| OpenFst | 1.09× | 1.06× to 1.14× |
| Draco | 1.05× | 0.99× to 1.12× |
| Gmsh | 1.03× | 1.00× to 1.08× |
| Cppcheck | 1.03× | one input |
| GEOS | 1.02× | 1.00× to 1.16× |
| bedtools | 1.01× | 1.00× to 1.04× |
| Clipper2 | 1.00× | one input |

- **Between sessions, a program's result moves by 1 to 2%.** A shorter run of the same library a few hours earlier gave the same speedups within 1%, except for Assimp, which was 2.3% higher.
- **Largest loss:** `expand7` of SymEngine runs at 0.96×. Over eight link orders it later came out at 0.97 to 0.98, probably because [our code is larger](../handover/gaps.md#code-size). The other losses are 1% or less.
- **Averages:** the geometric mean over the inputs of a program, then over the programs, so every program counts the same.
- **Small differences can come from code layout.** Where the linker puts a function can change the time by several percent. So we take the median of three to five link orders for eight of the real programs. fastBPE, OpenFst, Clipper2 and the classic programs have one, so differences of a few percent there may mean nothing.
- **Machine:** one core of a Ryzen 9 9950X3D with 32 MB of L3 cache, under WSL, with GCC 15.2 and `-O3 -march=znver5`. Gmsh also has `-ffp-contract=off`, in both versions.
- **The clock wasn't fixed.** The CPU ran with boost on, under the Windows power plan High performance. In every round the versions of a program ran back to back in random order, so slow changes of the clock should affect them about equally.
- **One at a time.** Each real program ran alone. We planned 11 runs for each input, or 5 where one takes over 10 seconds, and four further link orders with 5 runs each, or 3 for Cppcheck. The time on the machine ran out before that: 27 of the 49 inputs have only 5 to 10 of their 11 runs, and most of the short programs have three or four link orders instead of five. What was cut didn't depend on which version was ahead. We left out runs that were disturbed, and those of an input that got fewer than three in one session. The classic programs, and those that the one command switched, ran up to three at once on cores of their own.
- **Version:** the library at commit 61e7db0. Changes merged after it are not in these numbers.
- **Only the types differ between the two builds.** Both use the same source, with small edits in some projects so that it compiles with either library. For example, OpenFst spells out some template parameters, and Assimp is built as C++20. Not every container is switched: `std::multimap` stays in Assimp, bedtools, Cppcheck, Gmsh, OpenFst and SymEngine, and Gmsh keeps the hash containers of `std`, because its mesh depends on the order in which they are walked.

</details>

## The pictures

[images](images) has the pictures of the README. They show the averages and inputs of the row with the best version, at the commit above. The one about pogo++ is from an older run, at commit ff42d03, and compares builds that all use the compiler's PGO. In that run Assimp had one added `reserve(64)`, and OpenFst two changed `throw` statements. The library no longer needs either. Its pattern of bits is a drawing, not data.
