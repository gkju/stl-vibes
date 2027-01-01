# mold with our search

**mold gets 2% slower with our `upper_bound`, and our sets and maps change nothing.** So the largest unswitched STL call of the blind study is not a gain waiting to be taken, at least on Zen 3.

mold 2.40.4 links itself, with debug information, on one thread. 15 rounds of five links each, GCC 15.2, `-march=x86-64-v3`, Ryzen 9 5950X, 1 January 2027. The linked files are the same byte for byte. Times come from [mold.sh](mold.sh).

| | Speed | Lowest and highest round |
| --- | --: | --: |
| std again | 1.00x | 0.99 to 1.01 |
| ours: sets and maps, through `tools/drop-in` | 1.00x | 0.97 to 1.01 |
| ours, and our search in `MergeableSection::get_fragment` | **0.976x** | 0.97 to 0.98 |
| std, glibc huge pages (mold brings its own mimalloc, so they do nothing) | 1.00x | 0.99 to 1.01 |

- `get_fragment` looks up a signed 64-bit offset in a vector of unsigned 32-bit numbers with `std::ranges::upper_bound`. `tools/drop-in` leaves calls of `std::ranges` alone. `tools/pointers` would switch this one, but its Clang libraries aren't installed here, so the one line was changed by hand.
- The function that looks up relocations, with everything inlined into it, takes 49% of the samples with `std`. With ours it is 26%, plus 19% in our search and 7% in `get_fragment`, so 51% together.
- Not measured: why. A likely reason is that the vectors are larger than the cache. There, `std`'s branches let the processor load the next element on a guess before the comparison is known, and a search without branches has to wait for each load.
- Without debug information the call hardly shows up in the profile.
