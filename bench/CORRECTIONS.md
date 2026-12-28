# Corrections to our benchmarks

On 28 December 2026 a review found faults in several of our benchmark programs. We checked each one against the code, and found some more of the same kind. This page lists them, what we did with the published numbers, and which files still have the faulty ones.

The containers and algorithms themselves were not affected, only how some of them were timed.

| Benchmark | What was wrong | Affected | Published numbers |
|---|---|---|---|
| [distribution/bench.cpp](distribution/bench.cpp), ascending keys | The keys to look for were made after the stored ones, so all of them were greater. Every search ended past the last key, and "search, then walk 10 keys" visited no key at all | `find_other`, `lower_bound` and `walk_10_keys` for `ascending`, including a 17× over `std::set` | Withdrawn |
| The same, drifting keys | Half of the searches were past the last key with 65,536 keys, and three in four with 16 | The same operations for `drifting` | Withdrawn. One plot in the [analysis](distribution/analysis/README.md) still includes `lower_bound` |
| [unordered/bench.cpp](unordered/bench.cpp), lookups that wait for the last | The next key was picked with the lowest bit of a sum. Every value in the maps was 1, so the order became 0, 0, 2, 2, 4, 4 and every second lookup repeated the one before. In sets the bit was random, and about every fourth lookup was a repeat | `find_dependent` | Withdrawn, and averages recalculated without it |
| [ordered/bench.cpp](ordered/bench.cpp) and [ordered/multi.cpp](ordered/multi.cpp), the same | The same way of picking keys, with random values, so about every fourth lookup was a repeat. If all keys are equal and odd, it was every second | `find_dependent`, also in [uarch/results](uarch/results) | Withdrawn |
| [ordered/bench.cpp](ordered/bench.cpp) and [ordered/writes.cpp](ordered/writes.cpp), mixed calls | Replacing a key was drawn as one event but made two calls. A share of `p` was therefore really `p / (2 - p)`: 0.5% instead of 1%, 5.3% instead of 10%, 33% instead of 50%, and 82% instead of 90% | `change_with_*_walks`, `*_contains`, `*_size`, `*_walks` | The times are right for the real shares, so the text now gives those. The files keep the old names |
| [sort/short.cpp](sort/short.cpp), keys written just before the sort | Each sort was meant to wait for the result of the last. The expression that linked them was always 0, so the processor could overlap them | The suite `fresh` | Fixed and [recorded again](sort/9950x3d-short.csv). `vibes::sort` does worse on it than the faulty numbers showed: with GCC it loses 31 of these 544 cases to `std::sort`, and the version before lost 51 |
| [ordered/bench.cpp](ordered/bench.cpp), memory | The container object was counted twice. That is 3 bytes too many for each element of a `std::set` with 16 elements, and less than 0.1 from 1,024 elements on | `bytes` | The one table row with 16 elements now gives only the difference |
| [ordered/tiny.cpp](ordered/tiny.cpp), memory of a copy | The formula mixed the original into it, so an empty `std::set` seemed to take 48 bytes and its copy 72 | `bytes_copy` | [tiny.csv](ordered/results/tiny.csv) is corrected. It follows exactly from the recorded numbers, up to rounding |

The programs are being fixed, each with a check that would have caught its fault. Then the affected measurements are repeated and published here, also where they get worse. Until then, don't use the rows listed above from the CSV files.

## Right, but easy to misread

- **The 30× for sparse polynomials** in the [classic programs](distribution/README.md#classic-programs) is measured correctly. But 97% of the exponents in the product's range occur, so a plain array suits it better than any map. The text now says so.
- **The average over the classic programs** is 1.63 with GCC and 1.56 with Clang. Two programs gain far more than the rest. Without them it is 1.49 and 1.43, and the [page](classic/README.md#results) now gives both.
- **Not affected:** the chained lookups in the [comparison with Boost](unordered/README.md#elements-of-different-sizes) and `find_waiting` in the distribution benchmark. They pick the next key in another way that repeats none.

## Numbers that did not match their recording

The same review compared the published numbers with the recorded files.

- **`fastwriteset` with a million keys** in the [wiki](../wiki/bminus.md): the table came from a run that was not recorded, and made the gain over `std::set` look up to 40% larger. It now has the numbers from [write-heavy.csv](ordered/results/write-heavy.csv). So do the cases where it loses, and the gains from moving keys with vector instructions.
- **Iterators with 16 keys**, on the same page: the numbers were measured, but only the older ones were in the repository. The newer ones are now in [iterators-small-gcc.csv](ordered/results/iterators-small-gcc.csv).
- **Gmsh** in the [sort benchmarks](sort/README.md): the medians are now in [9950x3d-gmsh.csv](sort/9950x3d-gmsh.csv).
- **Taken out, because no recording was kept:** a bedtools table with 60 runs, now replaced by the recorded 30 runs of one input, and the gains of `copy_if` and others in the wiki's [algorithms page](../wiki/algorithms.md). That page now has recorded numbers, also against plain loops. We also took out an outside timing of the sparse polynomial with a plain array.
- **The average over the classic programs** with Clang was rounded wrongly, 1.57 instead of 1.56.
