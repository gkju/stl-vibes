# vqsort: sorting with SIMD

**In short:** Quicksort, with every step rebuilt to handle a whole vector of keys at once instead of one key at a time.

It comes from the paper [Vectorized and performance-portable Quicksort](https://arxiv.org/abs/2205.05982) (Blacher, Giesen, Sanders and Wassenberg, 2022). The code is part of [Highway](https://github.com/google/highway/tree/master/hwy/contrib/sort), Google's SIMD library.

The plan is the same as in [`std::sort`](algorithms.md#sorting). Only the parts are different:

| Step | `std::sort` | vqsort |
|---|---|---|
| Pick a pivot | The middle one of a few keys | The middle one of many keys, from random places |
| Split around it | One key at a time, or in small blocks | A vector at a time |
| Finish small pieces | Insertion sort, up to about 32 keys | A sorting network, up to 256 keys |
| Bad luck | Heap sort | Heap sort |

**Ours:** A first version is written with AVX-512 and starts from the paper's ideas. Small arrays have their own code, so it is faster than `std::sort` at nearly every size.

<details>
<summary>Where ours differs from the paper</summary>

- It only knows AVX-512, and that is decided when you compile. Without it, it calls `std::sort`.
- It has no 128-bit keys and no version for several threads.
- It packs keys inside a register and then stores them, instead of packing straight to memory. In a quick test with GCC on our CPU this was 2 to 9% faster.
- The "random" places for the pivot come from a fixed seed, so the same input is always sorted the same way. Someone who knows the seed could build a bad input, and then [a slower but safe way](#equal-keys-and-bad-luck) takes over.
- It keeps `-0.0` and `0.0` as separate values. NaN is not supported, the same as `std::sort`.

</details>

<details>
<summary>Where ours wins and where it loses</summary>

Compared with `std::sort` from GCC and Clang, on one Ryzen 9 9950X3D under WSL. The [benchmark page](../bench/sort/README.md) has the details.

| Input | Result |
|---|---|
| Random keys, 2 to 8 | About 6 to 10 times faster |
| Random keys, 1,000 or more | About 10 to 30 times faster |
| Keys that are already in order | Faster from 9 keys on, because it checks for that first |
| Exactly 5 or 6 keys, always in order | Up to 1 ns slower |
| 12 keys that were copied into place just before | About 20 ns instead of 15 to 18. Other numbers of keys are being [measured again](https://github.com/gkju/stl-vibes/blob/main/bench/CORRECTIONS.md) |

</details>

## Splitting around the pivot

**In short:** Compare a vector of keys with the pivot, then pack the small ones to the left and the large ones to the right.

![Splitting one vector into small and large keys](diagrams/vq-split.svg)

- **AVX-512 has an instruction for the packing**, called compress. With 32-bit keys it handles 16 at once.
- **Ordinary quicksort guesses.** On random keys the CPU guesses the outcome of each comparison wrong about half the time, and each miss is slow. Here there is nothing to guess.

It also works in place, without a second array. The trick is to make some room first.

![Making gaps at both ends and filling them](diagrams/vq-partition.svg)

<details>
<summary>CPUs without a compress instruction</summary>

AVX2 and NEON don't have one. There, vqsort turns the comparison into a small number and looks up a ready-made shuffle for it in a table. The shuffle puts the small keys first and the large keys last. This is slower, but still has no branches.

</details>

<details>
<summary>More detail on the loop</summary>

- It handles four vectors per round, so it lifts out four from each end, not one.
- Keys left over because they don't fill a vector go through a small buffer.
- The order of equal keys is lost here, which is why vqsort isn't stable.

</details>

## Sorting small pieces

**In short:** Once a piece is down to 256 keys, stop splitting. Lay it out as a grid, sort all the columns at once, and merge them.

![Sorting a grid by columns, then merging](diagrams/vq-small.svg)

- **It uses a sorting network.** That is a fixed list of "compare these two and swap if needed" steps, the same whatever the data is.
- **One step works on two whole rows.** A single `min` and a single `max` instruction do it for every column together.
- **The merging is a network too**, so this part has no unpredictable branches either.

<details>
<summary>Why columns and not rows</summary>

Comparing two vectors is cheap. Comparing keys inside one vector needs extra shuffles. Sorting by columns only ever compares vector with vector.

Most designs then turn the grid on its side, so that the sorted columns become rows. vqsort skips that and merges the columns where they are.

The grid has 16 rows, and as many columns as fit in a vector, up to 16. That gives 256 keys for 32-bit numbers with AVX-512, and 128 for 64-bit ones. Pieces that don't fill the grid are padded with a value that sorts last.

Ours uses fewer rows for smaller pieces, and none at all for up to 8 keys. Five to eight keys that are already in order are done after one look. With the full grid, sorting 2 keys took as long as sorting 16.

</details>

## Picking the pivot

**In short:** Sample more keys than usual, because a better pivot means fewer rounds of splitting.

![From nine cache lines to one pivot](diagrams/vq-pivot.svg)

- **Whole cache lines are read**, since the CPU fetches 64 bytes even if you want only 4.
- **The places are random**, so it is hard to build an input that always gives a bad pivot.

<details>
<summary>What today's code does instead</summary>

Highway's code has moved on since the paper. In December 2026:

- It reads six cache lines, reduces them to two by medians, sorts those and picks a pivot near the middle.
- Shorter ranges use a cheaper pick from nine evenly spread keys.
- It has special cases for samples that are all equal, and for ranges with only two different values.
- On CPUs with narrow vectors it also checks whether the input is already sorted.

</details>

## Equal keys and bad luck

- **Many equal keys** can leave the right side empty. vqsort then looks for the smallest and largest key. If they are the same, everything is equal and it is done. If not, it splits off the first value in the order, so each round always makes progress.
- **Too many bad splits** switch it to heap sort, as in `std::sort`. This keeps the worst case at n log n, but heap sort is slower, so it is only a safety net.

**Ours** adds a step. A heap reads all over the array, which is slow once the array no longer fits into the cache. So after a bad split ours reads all keys to find a pivot that can't be bad, and splits again. Only pieces of up to 1 MiB go to heap sort. Even if every ordinary pivot is as bad as it can be, sorting takes 2 to 5 times as long as usual.

## How fast it is

**In short:** The paper reports 9 to 20 times faster than `std::sort` with AVX-512, on random numbers and one core.

<details>
<summary>The paper's numbers</summary>

One million random keys on one core of an Intel Xeon Gold 6154, compared with Clang's `std::sort` of the time. These are the authors' results. We did not measure them.

| Key | With AVX-512 | With AVX2 |
|---|---|---|
| 32-bit float | 19 times faster | 12 times |
| 32-bit int | 20 times | 14 times |
| 64-bit int | 20 times | 11 times |
| 128-bit int | 9 times | 4 times |

On an Apple M1 Max, whose vectors are only 16 bytes, it was 3 to 8 times faster.

Highway's own notes add that other sorts, such as pdqsort, can be about twice as fast as that `std::sort`. Against those, the gain is about half as large.

</details>

## What it can't do

- **Only plain numbers.** Integers of 16 to 128 bits and floats of 32 or 64 bits.
- **Only up or down.** You can't pass your own comparison function, because SIMD can't run any code you like on many keys at once.
- **It isn't stable.** Equal keys can change places. For plain numbers you can't tell, but it matters when a key has a value attached.

A real `std::sort` has to accept any type and any comparison. So a version like this can only be a fast path for the simple cases, with an ordinary sort behind it.

<details>
<summary>Sorting keys with a value attached</summary>

Pack a 64-bit key and a 64-bit value into one 128-bit number, with the key in the high half, and sort those. If the value is the row number, equal keys also stay in their original order.

</details>
