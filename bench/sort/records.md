# Sorting small records

[records.cpp](records.cpp) times `std::sort`, a second copy of the same call as a control, and `vibes::sort`. Build the same source with the include directory of each revision you want to test.

```sh
mkdir -p build
flags="-std=c++20 -O3 -march=x86-64-v3 -falign-functions=64 -falign-loops=64 -Iinclude"
g++-15 $flags -fno-ipa-icf bench/sort/records.cpp -o build/records-gcc
clang++-21 $flags bench/sort/records.cpp -o build/records-clang
for compiler in gcc clang; do
    for bytes in 8 12 16 20 24 28 32; do
        build/records-$compiler "$bytes" fresh 9 0 2 3 8 16 17 32 33 65 129 511 1000 16381 65536 1000000
    done
done
```

The arguments are the width in bytes, input mode, number of timed rounds and one or more lengths. Zero mixes lengths from 2 through 32. The comparator reads only the first word of an array of 32-bit words. Its last word identifies the original record. An untimed round checks sortedness, the full contents of every record and that each appears exactly once.

Each length gets random keys, increasing keys, decreasing keys and random draws from seven keys. A batch has about 32,768 records or one array if it is longer. Every method gets the same input within a round. The order of the three calls is shuffled each round.

| Mode | Input and timed work |
| --- | --- |
| `fresh` | New arrays each round. Only the batch of sorts is timed. |
| `repeat` | For a fixed length the same array appears throughout the batch and in every round. For mixed lengths the same batch repeats. Copying is outside the clock. |
| `written` | New arrays each round. The clock includes copying each array just before sorting it. |

The CSV columns are width, length, key distribution, nanoseconds per sort for `std` and `vibes`, speedup and control. Times are medians. Speedup is the median of the paired ratios `std / vibes`, so a value below one is a loss. The control is the corresponding ratio of the two calls to `std`. It can move with code placement, especially when repeating a single short array. Keep those readings when reporting small differences.
