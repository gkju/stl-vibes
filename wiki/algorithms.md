# Algorithms

## Sorting

**In short:** `std::sort` is quicksort with two helpers: insertion sort for small pieces and heap sort for bad luck. The mix is called introsort.

![How std::sort chooses its method](diagrams/sorting.svg)

- **The pivot is a middle value of a few samples**, not a random pick.
- **Small means** up to 16 elements with GCC, fewer than 24 with Clang, and up to 32 with MSVC.
- **`stable_sort` is a merge sort.** It keeps equal elements in order and uses extra memory to do it.
- **`nth_element`** partitions the same way, but only continues on the side that holds the answer.
- **`partial_sort`** keeps the smallest elements seen so far in a heap.

<details>
<summary>What Clang does differently</summary>

- For numbers with the normal `<`, it compares 64 elements at a time, records the answers as bits, and swaps by bit position. This avoids branches the CPU would guess wrong.
- It notices sorted input. On a million sorted ints, it made about a tenth as many comparisons as on random ones. GCC's made slightly more than on random ones.
- It handles many equal values specially, with the same saving.
- Its `nth_element` has no fallback for bad luck. GCC's switches to a heap.

</details>

<details>
<summary>stable_sort and its extra memory</summary>

- **GCC** borrows room for half the elements, starts from sorted runs of 7 and merges them.
- **Clang** borrows room for all of them, and uses insertion sort alone for up to 128 simple elements. For between about a thousand and a few tens of thousands of plain numbers in normal order, it uses radix sort, which never compares elements at all.
- If the memory isn't available, both still work, only more slowly.

</details>

**Ours:** A first version is written with AVX-512. It starts from the ideas of [vqsort](vqsort.md), which does the same job with SIMD. It is much faster on large random arrays, and slower on very small ones and some that are already in order.

## Searching, counting and filtering

**In short:** The standard versions are plain loops, one element at a time. The library relies on the compiler to turn them into SIMD, or passes the job to a C function such as `memchr`.

- **Copying, filling and comparing** simple types become `memmove`, `memset` and `memcmp`.
- **`find` on bytes** becomes `memchr`.
- **`lower_bound`** is an ordinary binary search, one comparison at a time.
- **MSVC is the exception.** It ships hand-written SSE4.2 and AVX2 versions of dozens of algorithms and picks one when the program runs.

<details>
<summary>What the compiler manages on its own</summary>

This is the baseline we have to beat. It is what came out for `vector<int>` with `-O3 -march=znver5`.

| Algorithm | GCC 15.2 | Clang 21.1.8 |
|---|---|---|
| `find` | SIMD | Calls `wmemchr` |
| `count` | SIMD | SIMD |
| `mismatch` | SIMD | SIMD, written by hand in the library |
| `equal` | Calls `memcmp` | Calls `bcmp` |
| `reverse` | SIMD | SIMD |
| `accumulate` | SIMD | SIMD |
| `min_element`, only the value used | SIMD | One at a time |
| `min_element`, position used | One at a time | One at a time |
| `copy_if` | One at a time | One at a time |
| `remove` | SIMD up to the first match, then one at a time | `wmemchr` up to the first match, then one at a time |
| `lower_bound` | One at a time | One at a time |

</details>

**Ours:** Written with AVX-512. It loads 64 bytes, compares them all at once and gets one bit per element.

![Finding and filtering sixteen ints at a time](diagrams/simd.svg)

| Job | How ours does it |
|---|---|
| `find`, `any_of`, `mismatch`, `equal` | Compare a block, take the first bit that matters |
| `count` | Compare a block, count the bits |
| `copy_if`, `remove`, `unique` | Compare a block, then pack the kept values together |
| `replace` | Compare a block, overwrite only the matches |
| `min_element`, `max_element` | One pass for the value, a second to find where it is |
| `fill`, `transform`, `accumulate` | Whole vectors where that keeps the result the same. The compiler already does well here, so there is little to gain |

<details>
<summary>When the fast path is used</summary>

All of these must be true. Otherwise it runs a plain loop or the `std::` version, with the same result.

- The program was compiled for a CPU with AVX-512. There is no check when it runs and no AVX2 version.
- The elements are integers of 1, 2, 4 or 8 bytes, `float` or `double`, side by side in memory. `accumulate` still adds floats one by one, because the order changes the rounding.
- There are at least eight elements. Some jobs need a full block of 64 bytes.
- For searches that stop at a match, the condition is written as `vibes::equal_to{x}` or `vibes::less_than{x}`. A lambda may not be safe to call on the elements after the match. Filters take any condition.
- Filtering 1-byte and 2-byte values also needs the VBMI2 extension.

</details>

<details>
<summary>What was measured so far</summary>

How many times as fast as GCC's `std::` version and as a plain loop, for `uint32_t` on the Ryzen 9 9950X3D. Medians of five repetitions, from the [recorded timings](https://github.com/gkju/stl-vibes/blob/51b3846dc2fb62a2a790eceafc8dd12c90e2800a465f426d669ffce9d523623c/bench/sequence/results/9950x3d.csv). They are from before the versions for floats and lambdas:

| | 1,000 elements, against `std` | against a plain loop | 100,000 elements, against `std` | against a plain loop |
|---|--:|--:|--:|--:|
| `find`, value absent | 1.58 | 1.62 | 1.14 | 1.27 |
| `count`, half match | 2.12 | 2.35 | 2.54 | 2.78 |
| `mismatch`, no difference | 1.07 | 1.07 | 1.08 | 1.01 |
| `min_element` | 10.2 | 1.09 | 11.9 | 1.05 |
| `minmax_element` | 11.1 | 3.33 | 34.3 | 1.70 |
| `inclusive_scan` | 3.68 | 3.85 | 3.43 | 3.47 |
| `accumulate` | 1.57 | 1.59 | 1.55 | 1.54 |
| `transform`, adding two ranges | 1.11 | 1.16 | 1.00 | 1.00 |
| `fill` | 1.00 | 1.00 | 1.01 | 0.93 |

- **A plain loop is often enough.** For `min_element`, two simple passes are nearly as fast as ours. The gain over `std` comes from the two passes, not from hand-written SIMD.
- **Filtering is left out.** These timings compare `copy_if` and `remove_copy` only with loops that branch on every element. Keeping a random half is the worst input for those. A loop without a branch is much faster on it.
- **It can lose on tiny jobs.** When the first element already matches, `find` takes 0.3 to 1.8 ns longer. The [benchmark page](https://github.com/gkju/stl-vibes/blob/main/bench/sequence/README.md) lists where the alternatives are faster.

</details>

## Adding things up

**In short:** `accumulate` adds strictly from left to right. `reduce` is allowed to change the order.

For integers the order makes no difference, and compilers use SIMD for both. For floats it changes the rounding, so `accumulate` has to go one by one.

<details>
<summary>What reduce does with that freedom</summary>

Without an execution policy, GCC's `reduce` adds in groups of four. Clang's is still a plain left-to-right loop.

With `std::execution::par`, GCC uses Intel's TBB library if it is installed, and otherwise runs on one thread. Clang's parallel algorithms are still marked experimental.

</details>

**Ours:** `accumulate` and `iota` use whole vectors for integers. `reduce` does so for floats too, since it may change the order. `inner_product` leaves the work to the compiler.
