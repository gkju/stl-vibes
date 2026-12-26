# C++ standard library implementation guide

Pick a **C++ edition and an overload** before choosing a data layout or instruction set. C++11 is the starting point for this guide. Later additions are separate targets. These notes describe what to test, without claiming the project implements every listed interface.

| Task | Implementation notes | API and examples |
| --- | --- | --- |
| Vectorise a scan, comparison, transform or reduction | [Algorithms and numeric operations](algorithms.md) | [Algorithms](https://en.cppreference.com/cpp/algorithm) · [Numerics](https://en.cppreference.com/cpp/numeric) |
| Implement `set`, `map` or a multi-key variant | [Ordered associative containers](ordered.md) | [set](https://en.cppreference.com/cpp/container/set) · [map](https://en.cppreference.com/cpp/container/map) |
| Implement a sequence, hash table, adaptor or view | [Container families](containers.md) | [Containers](https://en.cppreference.com/cpp/container) · [Strings](https://en.cppreference.com/cpp/string) |
| Check whether a particular input works | [Iterators and ranges](containers.md#iterators-and-ranges) | [Named requirements](https://en.cppreference.com/cpp/named_req) · [Iterators](https://en.cppreference.com/cpp/iterator) · [Ranges](https://en.cppreference.com/cpp/ranges) |

## Pick a reference edition

The published ISO/IEC 14882 edition governs conformance. [ISO lists C++23 as ISO/IEC 14882:2024](https://www.iso.org/standard/83626.html). The freely accessible [WG21 working drafts](https://www.open-std.org/jtc1/sc22/wg21/docs/standards) are practical references and can differ from the published wording. The table uses [versioned snapshots indexed by cppreference](https://en.cppreference.com/cpp/links) and [Tim Song’s HTML renderings](https://github.com/timsong-cpp/cppwp).

| Target | Public draft | Containers | Iterators | Ranges | Algorithms | Numeric algorithms |
| --- | --- | --- | --- | --- | --- | --- |
| C++11 | [N3337](https://timsong-cpp.github.io/cppwp/n3337/) · [PDF](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2012/n3337.pdf) | [23](https://timsong-cpp.github.io/cppwp/n3337/containers) | [24](https://timsong-cpp.github.io/cppwp/n3337/iterators) | — | [25](https://timsong-cpp.github.io/cppwp/n3337/algorithms) | [26.7](https://timsong-cpp.github.io/cppwp/n3337/numeric.ops) |
| C++14 | [N4140](https://timsong-cpp.github.io/cppwp/n4140/) · [PDF](https://timsong-cpp.github.io/cppwp/n4140/draft.pdf) | [23](https://timsong-cpp.github.io/cppwp/n4140/containers) | [24](https://timsong-cpp.github.io/cppwp/n4140/iterators) | — | [25](https://timsong-cpp.github.io/cppwp/n4140/algorithms) | [26.7](https://timsong-cpp.github.io/cppwp/n4140/numeric.ops) |
| C++17 | [N4659](https://timsong-cpp.github.io/cppwp/n4659/) · [PDF](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2017/n4659.pdf) | [26](https://timsong-cpp.github.io/cppwp/n4659/containers) | [27](https://timsong-cpp.github.io/cppwp/n4659/iterators) | — | [28](https://timsong-cpp.github.io/cppwp/n4659/algorithms) | [29.8](https://timsong-cpp.github.io/cppwp/n4659/numeric.ops) |
| C++20 | [N4861](https://timsong-cpp.github.io/cppwp/n4861/) · [PDF](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2020/n4861.pdf) | [22](https://timsong-cpp.github.io/cppwp/n4861/containers) | [23](https://timsong-cpp.github.io/cppwp/n4861/iterators) | [24](https://timsong-cpp.github.io/cppwp/n4861/ranges) | [25](https://timsong-cpp.github.io/cppwp/n4861/algorithms) | [25.10](https://timsong-cpp.github.io/cppwp/n4861/numeric.ops) |
| C++23 | [N4950](https://timsong-cpp.github.io/cppwp/n4950/) · [PDF](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2023/n4950.pdf) | [24](https://timsong-cpp.github.io/cppwp/n4950/containers) | [25](https://timsong-cpp.github.io/cppwp/n4950/iterators) | [26](https://timsong-cpp.github.io/cppwp/n4950/ranges) | [27](https://timsong-cpp.github.io/cppwp/n4950/algorithms) | [27.10](https://timsong-cpp.github.io/cppwp/n4950/numeric.ops) |
| C++26 draft | [N5050 PDF](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/n5050.pdf) · [editor’s report](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/n5051.html) | 23 | 24 | 25 | 26 | 26.10 |

N3337 is an early post-publication C++11 draft with editorial changes. N5050 is a **June 2026 snapshot**. Treat its features as provisional. The [live working draft](https://eel.is/c++draft/) can contain work for later editions. A clause label such as `[alg.find]` is usually a better search key than its section number.

## What changes by edition

| Edition | Relevant changes to check |
| --- | --- |
| C++11 | Move-aware containers, allocators and emplacement, `array`, `forward_list`, unordered containers, `all_of` / `any_of` / `none_of`, `find_if_not`, `copy_if`, `move`, `partition_point`, heap checks, `iota` and `shuffle`. Earlier facilities such as `sort`, `map` and `set` are already present. |
| C++14 | Four-iterator overloads of `equal`, `mismatch` and `is_permutation`. Transparent ordered lookup using `Compare::is_transparent`. |
| C++17 | Execution policies, reductions and scans, `for_each_n`, `sample`, `clamp`, node handles, `merge`, `try_emplace`, `insert_or_assign`, `pmr` and `string_view`. `random_shuffle` is removed. |
| C++20 | Concepts, ranges algorithms and projections, many `constexpr` algorithms, `span`, `unseq`, shifts, `contains` on associative containers, transparent unordered lookup, `erase_if` and three-way comparison. |
| C++23 | Range construction and insertion, flat associative adaptors, `mdspan`, heterogeneous erasure and extraction, ranges folds, `find_last`, `contains`, `starts_with`, `ends_with` and `ranges::to`. |
| C++26 draft | In N5050 see `[simd]` for `<simd>`, `[alg.find]` for ranges policy overloads and default value types, `[map.access]` for more heterogeneous operations, and `[hive]` and `[inplace.vector]` for new sequences. |

Check [library feature-test macros](https://en.cppreference.com/cpp/feature_test) as well as the compiler mode when selecting a reference implementation for tests. A library may ship defect corrections in older language modes or implement only part of a newer edition.

## Read the contract

1. **Find the declaration.** Check iterator category, result and reference types, overload participation, `constexpr` and `noexcept`. Keep project declarations in a project namespace. [Namespace rules](https://timsong-cpp.github.io/cppwp/n4950/namespace.std) restrict additions to `std`.
2. **Read the shared requirements and the operation.** Check [library specification conventions](https://timsong-cpp.github.io/cppwp/n4950/structure.specifications), [type requirements](https://timsong-cpp.github.io/cppwp/n4950/utility.requirements), [algorithm requirements](https://timsong-cpp.github.io/cppwp/n4950/algorithms.requirements) or [container requirements](https://timsong-cpp.github.io/cppwp/n4950/container.requirements). Separate constraints on the declaration, requirements on callers and guarantees on return.
3. **Record observable effects.** Include exceptions, aliasing, order, iterator and reference validity, and the units of any complexity bound. Measure comparisons, user calls, moves or allocations as applicable. Faster elapsed time alone cannot establish the bound.
4. **Check corrections.** Use cppreference’s defect tables to find [accepted LWG issues](https://cplusplus.github.io/LWG/lwg-defects.html) and distinguish [open issues](https://cplusplus.github.io/LWG/lwg-active.html). Document the resolution used when it changes the target wording. For example, [LWG 2469](https://cplusplus.github.io/LWG/issue2469) explains the revised construction requirements for `map::operator[]`.
5. **Compare only guaranteed behaviour.** Check against the same standard library overload and an independent invariant. A different valid heap layout, order among equivalent elements after `sort`, or permitted floating-point reduction result can be correct. Keep benchmark input profiles separate from the inputs used to check conformance.

## Offline lookup

From the repository root, run

```sh
python3 tools/standards.py
```

The [helper](../tools/standards.py) downloads the six public drafts (about 40 MiB) into `cache/standards/` and verifies their SHA-256 digests. Existing verified files work offline. The repository ignores this cache.

With Poppler’s `pdftotext` on PATH, the same command creates searchable UTF-8 text and **`cache/standards/index.html`**. Open it locally, search for `alg.find`, `associative.reqmts` or `map.access`, and select a section number to open its PDF page. The index matches printed heading labels. A missing match can indicate a renamed or wrapped heading. Use the PDF for tables, operators and exact wording.

```sh
# Compare the C++11 and C++23 lookup rules or find an overload in the text.
grep -nF '[associative.reqmts]' cache/standards/n3337.txt cache/standards/n4950.txt
grep -nF 'try_emplace(' cache/standards/n4950.txt
```
