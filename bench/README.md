# How we measure

These are the rules and conditions behind the averages in the [README](../README.md#results). Each folder here has the benchmarks of one component, with its own page.

Our headline numbers follow these rules:

- **Hash containers are always the ones that keep the guarantees of `std`.** Real programs use those guarantees. An LRU cache, for example, keeps pointers to its elements.
- **Ordered containers use the best of the three versions** for each program, because a relaxed one isn't always faster.
- **An ordered container stays ordered.** Where a program never uses the order, a hash table can be faster, but swapping one in would compare two different things. No headline number does that.
- **An ordered container is relaxed only where the code allows it.** A [checker](../tools/README.md) built on Clang reads the program and looks for pointers, references and iterators that are used after a change. We use a relaxed type only where it finds none, and only if the program's output stays the same. The checker can miss a use, for example in code that it doesn't read, so it is strong evidence but not a proof.
- **Chosen on one input, timed on another.** The choice is made on training inputs, and stays fixed when we time.
- **Both averages.** Next to the headline number we give the average with only the types that keep the guarantees of `std`.
- **The [one command](../README.md#speed-up-a-whole-project) is not what the table shows.** It also picks relaxed hash tables where it finds them safe. Its own timings are being repeated with a stricter checker.

| Speed relative to `std`, higher is better | 11 real programs | 23 classic programs |
| --- | --: | --: |
| Only versions that keep the guarantees of `std` | 1.13× | 1.76× |
| Best version of the ordered containers for each program, hash containers that keep the guarantees of `std` | 1.12× | 1.81× |

The real programs are open-source ones such as Assimp and HiGHS, timed as a whole. The [classic programs](classic/README.md) are short textbook ones that spend most of their time in containers and sorts, so they gain more. They range from 1.00× to 5.20×. Without the two that gain most, their averages are 1.60× and 1.65×.

For the real programs, the two rows differ only in bedtools. The relaxed type was faster there on the training inputs, but slightly slower on average on the timed ones.

<details>
<summary>Each real program, and how we timed them</summary>

With only the versions that keep the guarantees of `std`:

| Program | Speed relative to `std` | Lowest and highest input |
| --- | --: | --: |
| fastBPE | 1.54× | 1.53× to 1.54× |
| SymEngine | 1.25× | 0.98× to 1.48× |
| Assimp | 1.24× | 1.23× to 1.25× |
| HiGHS | 1.14× | 1.00× to 1.81× |
| OpenFst | 1.11× | 1.08× to 1.17× |
| Draco | 1.09× | 1.01× to 1.17× |
| Cppcheck | 1.04× | one input |
| Gmsh | 1.03× | 1.00× to 1.08× |
| GEOS | 1.03× | 0.99× to 1.15× |
| bedtools | 1.01× | 0.95× to 1.07× |
| Clipper2 | 1.00× | one input |

- **Between sessions, a program's result moves by 1 to 2%.** We timed Assimp and OpenFst again on another occasion, and the same builds gave 1.23× and 1.10×.
- **Largest loss:** `bedtools merge` runs at 0.95×, and at 0.94× with the relaxed type.
- **Averages:** the geometric mean over the inputs of a program, then over the programs, so every program counts the same.
- **Small differences can come from code layout.** Where the linker puts a function can change the time by several percent. So we take the median of five link orders for eight of the real programs. fastBPE, OpenFst, Clipper2 and the classic programs have one, so differences of a few percent there may mean nothing.
- **Machine:** one core of a Ryzen 9 9950X3D with 32 MB of L3 cache, under WSL, with GCC 15.2 and `-O3 -march=znver5`. Gmsh also has `-ffp-contract=off`, in both versions.
- **The clock wasn't fixed.** The CPU ran with boost on, under the Windows power plan High performance. In every round the versions of a program ran back to back in random order, so slow changes of the clock should affect them about equally.
- **Version:** the library at commit ff42d03. Changes merged after it are not in these numbers.
- **Only the types change, with three exceptions.** The first two are no longer needed:
  - Assimp got one `reserve(64)`. It has an equality that calls some vertices equal although their hashes differ, which the standard forbids. Without the `reserve`, our smallest tables found one more match than `std` at that commit, and the output had one vertex fewer in 435,698. They now compare the hashes as well. At 34270aa Assimp runs unchanged, gives the same vertices as with `std`, and is 1.23× as fast.
  - OpenFst is built without exceptions, so two `throw` statements in our library were changed to call the function that `std` calls there. At 34270aa the library needs no change for it. The output is the same byte for byte, and OpenFst is 1.10× as fast.
  - Gmsh keeps the hash containers of `std`, because its mesh depends on the order in which they are walked.

</details>

## The pictures

[images](images) has the pictures of the README. They show the averages and inputs of the row with the best version, at the commit above. The one about pogo++ compares builds that all use the compiler's PGO. Its pattern of bits is a drawing, not data.
