# Vectors

## `std::vector`

**In short:** One block of heap memory with the elements side by side. When it is full, it gets a bigger block and moves everything over.

![How a vector grows](diagrams/vector.svg)

- **The object is just three pointers**, 24 bytes: where the data begins, where it ends, and where the block ends.
- **It doubles when full** with GCC and Clang, so pushing one at a time gives room for 1, 2, 4, 8 and so on. MSVC grows by half.
- **Growing invalidates pointers** and iterators into the vector, because the elements now live somewhere else.
- **An empty vector** allocates nothing.

<details>
<summary>Move or copy when growing?</summary>

Elements are moved if their move constructor promises not to throw. If it might throw, they are copied, so that a failure halfway leaves the old vector intact. Forgetting `noexcept` on a move constructor therefore makes growth slower without any warning.

Simple types such as `int` are moved with a single memory copy.

</details>

**Ours:** Written by Codex as `vibes::vector`, and the same basic design. It holds a pointer, a size and a capacity in 24 bytes, doubles when full, and follows the same move-or-copy rule. It has no SIMD of its own.

<details>
<summary>Where ours differs from the standard one</summary>

- Only `std::allocator` works. Custom allocators are not supported.
- It is not usable in `constexpr` code.
- Copy-assignment always allocates a new block, where the standard versions reuse the old one if it is big enough.
- `erase` and `erase_if` use our own `remove`, which can use AVX-512.
- It is tested with 10,000 random operations checked step by step against `std::vector`.

</details>

## `std::vector<bool>`

**In short:** A special case that packs eight values into each byte. It saves memory, but it isn't really a container of `bool`.

![Packed bits compared with ordinary bools](diagrams/bits.svg)

- **You can't take the address of an element**, because a single bit has no address. `v[0]` returns a small helper object instead of a `bool&`.
- **Counting is fast**, because Clang's library counts 64 bits at a time.

**Ours:** `vibes::vector<bool>` stores ordinary bools, like any other vector. It uses eight times the memory, and `v[0]` is a real `bool&`. The standard requires the reference to be a helper object, so this is a deliberate difference.

## `std::inplace_vector`

**In short:** A vector with a fixed maximum size, stored inside the object. It never touches the heap.

- `inplace_vector<int, 4>` is room for four ints plus a count.
- Adding a fifth element throws `std::bad_alloc`.
- It is part of the C++26 draft. GCC 16 has it. GCC 15.2 and Clang 21 don't.

**Ours:** Not started.
