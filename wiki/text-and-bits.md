# Numbers and bits

## `std::bitset`

**In short:** An array of 64-bit words inside the object, one bit per flag. It never uses the heap.

- `bitset<64>` is 8 bytes and `bitset<65>` is 16, because it grows a word at a time.
- `&`, `|` and `^` work on 64 bits at once.
- `count()` counts a whole word at a time, with a single CPU instruction if the build allows it.

**Ours:** Not started.

## `std::to_chars` and `std::from_chars`

**In short:** The fast way to turn numbers into text and back. They ignore the language settings and allocate no strings.

- **Integers to text** go two digits at a time, looked up in a table from "00" to "99".
- **Floats to text** use an algorithm called Ryū, which finds the shortest text that reads back as exactly the same number.
- **Text to floats** takes a quick route that is right for nearly all inputs, and a slower exact one for the rest.

<details>
<summary>Which code each library uses for text to floats</summary>

- **GCC** includes the fast_float library.
- **Clang** shares code with LLVM's C library, for `float` and `double`.

Both use the Eisel-Lemire method as the quick route.

</details>

**Ours:** We use the standard ones. Our versions of `stoi`, `stod` and `>>` for numbers on file and string streams use `from_chars` or a short loop where that gives the same answer, and ask the standard ones for everything else.
