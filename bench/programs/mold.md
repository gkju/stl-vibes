# mold with our search

**With the new `upper_bound` of the branch `faster-upper-bound`, mold links 6% faster than with `std`. The search on `main` made it 2% slower. Our sets and maps change nothing.**

| Only the search replaced, 12 rounds of five links each, 2 January 2027 | Speed | Lowest and highest round |
| --- | --: | --: |
| std again | 1.00x | 0.99 to 1.02 |
| search on `main` (df64cbc), with our sets and maps | 0.978x | 0.96 to 0.99 |
| new search (36d11ec) | **1.062x** | 1.05 to 1.08 |

Separate runs in which the link order of mold itself varied gave 1.05x for the new search, see `handover/bounds.md` on that branch.

**Why the old one lost:** it found the index faster than `std` (28 against 45 ns), but mold then reads a pointer and the fragment behind it, and that read misses the cache. The branches of `std` let the processor guess the index and start that read early. Our search had to finish about 12 steps that wait for each other first, so search and reads together took 61 ns against 57. The new one has a shorter chain of steps and one branch, and takes 38 ns. The vectors themselves are in the cache: 99.7% of the calls use the same one as the call before, and the longest has 53,959 entries.

## First measurement, 1 January 2027

mold 2.40.4 links itself, with debug information, on one thread. 15 rounds of five links each, GCC 15.2, `-march=x86-64-v3`, Ryzen 9 5950X, 1 January 2027. The linked files are the same byte for byte. Times come from [mold.sh](mold.sh).

| | Speed | Lowest and highest round |
| --- | --: | --: |
| std again | 1.00x | 0.99 to 1.01 |
| ours: sets and maps, through `tools/drop-in` | 1.00x | 0.97 to 1.01 |
| ours, and our search in `MergeableSection::get_fragment` | **0.976x** | 0.97 to 0.98 |
| std, glibc huge pages (mold brings its own mimalloc, so they do nothing) | 1.00x | 0.99 to 1.01 |

- `get_fragment` looks up a signed 64-bit offset in a vector of unsigned 32-bit numbers with `std::ranges::upper_bound`. `tools/drop-in` leaves calls of `std::ranges` alone. `tools/pointers` would switch this one, but its Clang libraries aren't installed here, so the one line was changed by hand.
- The function that looks up relocations, with everything inlined into it, takes 49% of the samples with `std`. With ours it is 26%, plus 19% in our search and 7% in `get_fragment`, so 51% together.
- Without debug information the call hardly shows up in the profile.
