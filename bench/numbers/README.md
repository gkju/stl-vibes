# Reading numbers from text

`vibes::stoi`, `stod` and their relatives, and `>>` on `vibes::ifstream`, `istringstream`, `fstream` and `stringstream`, against `std`. For a stream you are given, such as `std::cin`, there is `vibes::read(in, value)`. [bench.cpp](bench.cpp) also times `std::from_chars` called directly, which shows how much of the time is the conversion itself.

```sh
g++ -std=c++20 -O3 -march=native -Iinclude bench/numbers/bench.cpp -o numbers -pthread && ./numbers > numbers.csv
```

Results, exceptions, stream states and rounding are those of `std`. Ordinary decimal numbers take a short route and everything else is handed to `std`.

- **Where it helps.** `std` goes through the C library, which looks up the language settings for every number, and its streams first copy each number out character by character. The largest gains are for `float` and `double` from a stream.
- **Where it loses.** Text that is handed to `std` is looked at twice, which adds up to about 10 ns each time: infinity, NaN, hexadecimal, results too large or too small for the type, and negative text for an unsigned type. The same goes for streams with a locale other than the classic one or a base other than 10, and for a number cut in two by the end of the stream's buffer.
- **What it does not change.** Code that receives one of our streams as a `std::istream&` reads as before. `long double` and wide strings always go to `std`.
- **`std::from_chars` is still the quickest** when you hold the characters yourself and don't need the locale, exceptions or leading spaces.
