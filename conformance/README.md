# Conformance tracker

Which standard library names exist in each C++ version, and how far ours have got. The order of work is in the [roadmap](../ROADMAP.md).

## Progress

<!-- begin generated -->
### By standard

Names in the headers we build, counted in the standard that introduced them.

| Standard | Names | API complete | Conforming | Of which tuned |
|---|---|---|---|---|
| [C++98/03](cpp98.md) | 547 | 17 | 210 | 0 |
| [C++11](cpp11.md) | 338 | 10 | 130 | 0 |
| [C++14](cpp14.md) | 3 | 0 | 0 | 0 |
| [C++17](cpp17.md) | 71 | 4 | 37 | 0 |
| [C++20](cpp20.md) | 185 | 0 | 159 | 0 |
| [C++23](cpp23.md) | 265 | 2 | 31 | 0 |
| [C++26](cpp26.md) | 122 | 0 | 0 | 0 |
| [C++29](cpp29.md) | 9 | 0 | 0 | 0 |
| **Total** | 1540 | 33 | 567 | 0 |

### By header

| Header | Since | Names | API complete | Conforming | Of which tuned | Work under way |
|---|---|---|---|---|---|---|
| `<algorithm>` | C++98/03 | 262 | 3 | 256 | 0 | tests/standard (execution policies run on the host library) |
| `<numeric>` | C++98/03 | 27 | 0 | 16 | 0 | tests/standard (execution policies run on the host library) |
| `<vector>` | C++98/03 | 104 | 0 | 0 | 0 | In progress (not in this repository yet) |
| `<string>` | C++98/03 | 121 | 0 | 0 | 0 |  |
| `<bitset>` | C++98/03 | 30 | 0 | 0 | 0 |  |
| `<deque>` | C++98/03 | 56 | 0 | 0 | 0 |  |
| `<list>` | C++98/03 | 60 | 0 | 0 | 0 |  |
| `<map>` | C++98/03 | 112 | 10 | 101 | 0 | tests/standard |
| `<set>` | C++98/03 | 105 | 10 | 95 | 0 | tests/standard |
| `<queue>` | C++98/03 | 40 | 0 | 0 | 0 |  |
| `<stack>` | C++98/03 | 23 | 0 | 0 | 0 |  |
| `<forward_list>` | C++11 | 50 | 0 | 0 | 0 |  |
| `<unordered_map>` | C++11 | 115 | 5 | 52 | 0 | tests/standard and include/vibes/unordered.hpp (no unordered_multimap yet) |
| `<unordered_set>` | C++11 | 108 | 5 | 47 | 0 | tests/standard and include/vibes/unordered.hpp (no unordered_multiset yet) |
| `<flat_map>` | C++23 | 110 | 0 | 0 | 0 |  |
| `<flat_set>` | C++23 | 95 | 0 | 0 | 0 |  |
| `<inplace_vector>` | C++26 | 53 | 0 | 0 | 0 |  |
| `<hive>` | C++26 | 58 | 0 | 0 | 0 |  |
| `<charconv>` | C++17 | 11 | 0 | 0 | 0 |  |

<!-- end generated -->

What counts here has passed the tests of libstdc++ and libc++, as C++20 and C++23, and our own tests of complexity, exceptions and iterators. See [tests/standard](../tests/standard/README.md), also for the failures that are left. In `<algorithm>` and `<numeric>`, calls that vectors don't help are those of the host library under our name.

Overloads share one entry, so a name counts as finished only when every overload up to the supported standard works. Names removed by C++20 are listed on the pages but not counted, because C++20 is the oldest mode we support (`FLOOR` in `render.py`).

The [sequence checks](../bench/sequence/README.md#current-coverage) compare representative algorithm and numeric calls with this inventory. Their name counts are separate from the per-overload standards checks required for `api`.

### Types outside the standard

These trade conformance for speed on purpose, so they have no entries in `api.csv` and do not count above. The names listed for `<map>`, `<set>`, `<unordered_map>` and `<unordered_set>` track only the conforming versions. The roadmap has the reasoning, for the [ordered](../ROADMAP.md#ordered-sets-and-maps) and the [unordered](../ROADMAP.md#hash-tables) ones.

| Types | Stand in for | Give up | Status |
|---|---|---|---|
| `fastset`, `fastmap` | `std::set` and `std::map`, by default | Pointer stability, standard iterators (they are lazy instead), node handles | First version in `include/vibes` |
| `fastfastset`, `fastfastmap` | The same, when no iterators are needed | All of the above, and iterators altogether | First version in `include/vibes` |
| `fastwriteset`, `fastwritemap` | The same, when changes are far more common than walks in order | All of the above, and reading from several threads without `sort_leaves()` | First version in `include/vibes` |
| `fastbufferset`, `fastbuffermap` | The same, for large sets | All of the above, and an answer from the inserts and erases that wait | First version in `include/vibes` |
| `fast_unordered_set`, `fast_unordered_map` | `std::unordered_set` and `std::unordered_map` | Pointer stability, standard iterators (they are lazy, and those of maps return a pair of references), buckets, node handles | In `include/vibes`, with a table that grows piece by piece |
| `fastfast_unordered_set`, `fastfast_unordered_map` | The same, when no iterators are needed | All of the above, and iterators altogether | In `include/vibes`, with a table that grows piece by piece |

## Updating it

Edit [status.csv](status.csv), then run `python conformance/render.py`. It needs Python 3.9 or later and no packages. `--check` reports stale pages and invalid rows without writing anything.

A row covers one name, a class with all its members, or a whole header when `name` is empty. The most specific row wins.

```csv
header,name,status,where,notes
numeric,reduce,done,PR 12,
vector,vector,api,PR 9,
vector,vector::insert_range,todo,,
```

### Status values

| Status | Meaning |
|---|---|
| `todo` | Not started. This is the default |
| `wip` | Being worked on. On a whole header it shows who owns it and leaves the names as `todo` |
| `api` | Every overload compiles with the right constraints, return types, `constexpr` and `noexcept` |
| `done` | `api`, plus tests for results, complexity, exception safety, iterator invalidation and the rules on the version pages |
| `tuned` | `done`, plus a measured win over the compiler's own auto-vectorised loop. The [roadmap](../ROADMAP.md#performance-bar) defines the measurement |
| `skip` | Deliberately left out. Say why in `notes` |

## Files

| File | Edited by | Contents |
|---|---|---|
| `status.csv` | Us | Our progress |
| `headers.csv` | Us | Every header, and whether we build it (`build`), postpone it (`later`), reuse the host library's (`reuse`), decide per component (`mixed`, for iterators) or leave it out (`host`) |
| `changes.csv` | Us | Rules that changed without a new name, with the paper that changed them |
| `api.csv` | `extract.py` | Each name with the standard that added, deprecated and removed it, and when it gained `constexpr` or an execution policy |
| `macros.csv` | `extract.py` | Feature-test macros and their values |
| `corrections.csv`, `cpp98.txt` | Us | Inputs to `extract.py` for what the drafts do not show |
| `cpp98.md` to `cpp29.md` | `render.py` | One page per standard |

## Where the data comes from

`extract.py` reads the header synopses and class definitions in the [LaTeX source of the standard](https://github.com/cplusplus/draft), using the last public draft of each version.

| Standard | Draft | Note |
|---|---|---|
| C++11, 14, 17 | N3337, N4140, N4659 | `<charconv>` was split from `<utility>` just after N4659 and is listed under its final header |
| C++20, 23 | N4861, N4950 | |
| C++26 | N5050 | Not published yet. The first ISO ballot failed in 2026 and a [second one was due to start in December](https://www.open-std.org/jtc1/sc22/wg21/docs/papers/2026/n5071), so recheck this page |
| C++29 | N5070 | Work in progress, December 2026 |

No LaTeX draft exists for C++98. Its list is the C++11 list reduced to the names that GCC 13 accepts with `-std=c++98`, minus the few that GCC offers there early, such as `vector::data` and `map::at`.

As a cross-check, the names in the headers we build were looked up in GCC 13 in each mode from C++11 to C++20. None of the 1,084 names tested in C++20 mode was missing. Constructors, destructors, conversions and a few result members cannot be looked up this way and were not tested. Neither were C++23 and later, because GCC 13 lacks many of those names.

Known limits:

- An entry is a name, not a signature. New overloads of an existing name appear only when `changes.csv` mentions them.
- `constexpr` and execution policy dates mean that at least one overload has it.
- `changes.csv` was written by hand and covers the changes that matter most here. It leaves out most library issue resolutions.
