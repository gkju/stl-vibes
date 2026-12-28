# Strings

## `std::string`

**In short:** Short text is stored inside the string object itself, so it needs no heap memory. Longer text goes to the heap.

![Where the characters of a string live](diagrams/string.svg)

- **Short means** up to 15 characters with GCC and MSVC, and up to 22 with Clang.
- **There is always a zero byte at the end**, so `c_str()` just returns the pointer it already has. An empty string is a lone zero byte inside the object, with no allocation.
- **When it runs out of room** it moves to a bigger heap block, about twice the size (1.5 times with MSVC).

<details>
<summary>Exact sizes in each library</summary>

| | GCC | Clang | MSVC |
|---|---|---|---|
| Size of the object | 32 bytes | 24 bytes | 32 bytes |
| Longest short `string` | 15 | 22 | 15 |
| Longest short `u16string` | 7 | 10 | 7 |
| Longest short `u32string` | 3 | 4 | 3 |
| Capacity while appending | 15, 30, 60, 120 | 22, 47, 95, 191 | grows by half |

</details>

<details>
<summary>How the string knows whether it is short</summary>

- **GCC** compares its pointer with the address of its own buffer. Reading is simple because the pointer is always right. The cost is that a short string points at itself, so it can't be moved by copying its bytes.
- **Clang** uses one bit in the first byte. It fits more characters into a smaller object, but each access has to check that bit first.
- **MSVC** looks at the capacity: more than 15 means the text is on the heap.

</details>

<details>
<summary>How searching works</summary>

`s.find("needle")` looks for the first letter with `memchr`, which the C library has already vectorised. At each hit it compares the whole word. This is fast for ordinary text and slow when the first letter is very common.

</details>

<details>
<summary>The old GCC string</summary>

Before GCC 5, copies of a string shared one heap buffer until somebody changed one of them (copy-on-write). All empty strings pointed to one shared static zero. C++11 ruled this design out, but the code is still there for old binaries.

</details>

**Ours:** `vibes::string` and `vibes::string_view` are the standard ones with their own searches, so they can be passed to code that expects the standard types.

- **Words:** compare the first and the last letter at 64 positions at once, and look at the rest only where both match.
- **Sets of characters**, as in `find_first_of(" \t\n")`: test 64 characters at once. The standard version checks them one by one.
- **Near answers**, as when trimming spaces: the first eight characters are checked one by one, because starting the vector code would take longer.
