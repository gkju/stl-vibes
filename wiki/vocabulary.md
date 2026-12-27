# Pointers and wrappers

We don't build these. Our code uses the standard library's versions, so that it works with everyone else's. They are here because their tricks are worth knowing.

## `std::shared_ptr`

**In short:** Two pointers. One goes to your object and one to a small block that counts the owners.

![One allocation compared with two](diagrams/shared.svg)

- **`make_shared` does one allocation** and puts the counts and the object together. `shared_ptr<T>(new T)` does two.
- **Copying one changes the count atomically**, which is slow when several threads do it. GCC skips that part while the program has a single thread.
- `unique_ptr` is just one pointer, with no extra cost.

## `std::function`

**In short:** Holds anything you can call. Small callables are stored inside it, and larger ones go to the heap.

<details>
<summary>What counts as small</summary>

| | GCC | Clang | MSVC |
|---|---|---|---|
| Size of the object | 32 bytes | 48 bytes | 64 bytes |
| A lambda capturing one or two pointers | Inside | Inside | Inside |
| A lambda capturing three pointers | Heap | Inside | Inside |
| A lambda capturing four pointers | Heap | Heap | Inside |
| A lambda capturing one `shared_ptr` | Heap | Inside | Inside |

GCC only keeps a callable inside if it can be copied byte by byte, and a `shared_ptr` can't be.

</details>

## `std::any`

**In short:** Holds one value of any type, and remembers which type it is. Small values stay inside.

With GCC, small means one pointer, 8 bytes. With Clang it is three pointers, 24 bytes. A `std::string` is therefore on the heap with GCC and inside with Clang.

## `std::optional` and `std::variant`

**In short:** Both keep the value inside the object and never use the heap.

- **`optional`** is the value plus a yes-or-no flag. Padding can double the size: `optional<int>` is 8 bytes.
- **`variant`** is as big as its largest option, plus a number that says which one is active.
- **`std::visit`** uses that number to pick the right function. GCC uses a `switch` for up to 11 options, and Clang uses a table of functions.
