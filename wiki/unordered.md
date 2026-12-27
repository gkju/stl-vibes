# Hash tables

## `std::unordered_map` and `std::unordered_set`

**In short:** The hash picks a bucket, and the bucket points into a linked list. Every element is its own heap node.

![Buckets pointing into one linked list](diagrams/hashing.svg)

- **All elements are on one list**, grouped by bucket. A bucket only marks where its group starts.
- **Finding something** means hashing it, dividing by the number of buckets, and walking that bucket's few nodes.
- **When there are more elements than buckets**, the table gets at least twice as many buckets and relinks the nodes. The elements themselves never move, so pointers stay valid.
- **An integer is its own hash** with GCC and Clang: `hash(42)` is 42.

<details>
<summary>Differences between the libraries</summary>

| | GCC | Clang | MSVC |
|---|---|---|---|
| Number of buckets | Primes: 13, 29, 59, 127 | Primes: 2, 5, 11, 23 | Powers of two, starting at 8 |
| Hash of an integer | The integer | The integer | FNV-1a over its bytes |
| Hash of a string | MurmurHash | CityHash | FNV-1a |
| Node for one `int` | 16 bytes | 24 bytes | not measured |
| List | One way | One way | Both ways |

Prime bucket counts make up for the plain integer hash: multiples of 8 would otherwise all land in a few buckets. MSVC mixes the bits instead, so it can use powers of two.

</details>

<details>
<summary>Small tricks</summary>

- Clang stores each element's hash in its node. GCC does this for strings but not for integers, which saves 8 bytes per element.
- With string keys and 20 elements or fewer, GCC skips hashing and compares them one by one.
- GCC and Clang allocate nothing for an empty table.
- In GCC and Clang, a bucket really points to the node *before* its first element. A one-way list needs that to unlink a node.

</details>

<details>
<summary>Why are other hash tables faster?</summary>

Tables such as Abseil's `flat_hash_map` keep elements directly in one array and check many slots at once with SIMD. The standard rules that out: pointers must survive growth, and the bucket interface is public.

</details>

**Ours:** There are three versions, described in [our hash tables](our-hash-tables.md). `vibes::unordered_map` keeps pointers valid, by giving elements a fixed place and searching a separate table of pointers. `fast_unordered_map` and `fastfast_unordered_map` keep the elements in the table and give up that promise.
