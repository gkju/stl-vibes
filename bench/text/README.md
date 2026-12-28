# Text searches

`vibes::string` and `vibes::string_view` are `std::string` and `std::string_view` with quicker `find`, `rfind`, `find_first_of`, `find_last_of` and their `not_of` forms. [bench.cpp](bench.cpp) times them against `std` and against plain code: `memmem` for words, and a loop with a table of 256 flags for sets of characters.

```sh
g++ -std=c++20 -O3 -march=native -Iinclude bench/text/bench.cpp -o text && ./text > text.csv
```

It prints two times per search. In the first, the searches are independent of each other. In the second, each waits for the answer to the one before, as when a parser goes on from where it found something.

- **Where it helps.** Text of 64 bytes and more, unless the answer is within the first few bytes.
- **Where it can lose.** Searching for a word whose first letter does not occur in a text of 100 to 1000 bytes. `std` then makes a single call to `memchr`, which has only one stream to read. Ours takes up to 10 ns more. Longer texts switch to `memchr` as well.
- **Without AVX-512** only the searches for sets of more than a few characters change. They use a table instead of a nested loop.
