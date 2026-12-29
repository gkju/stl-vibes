#pragma once

#include "sort.hpp"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <memory>
#include <new>
#include <utility>

// Samplesort after Axtmann, Witt, Ferizovic and Sanders, "In-place Parallel Super
// Scalar Samplesort (IPS4o)", https://arxiv.org/abs/1705.02257, and its extended
// version https://arxiv.org/abs/2009.13569. Written from the papers for AVX-512.
// Two things differ. Keys walk down the splitter tree a vector at a time, and
// buckets go to the vectorised quicksort long before they are 16 keys small.

namespace vibes::detail::sorting {

#if VIBES_SORT_AVX512

inline constexpr int max_log_buckets = 8;
// One more bit for the buckets of keys equal to a splitter.
inline constexpr std::size_t max_buckets = std::size_t{2} << max_log_buckets;
inline constexpr std::size_t block_bytes = 2048;
template<class T>
inline constexpr std::size_t block = block_bytes / sizeof(T);

template<class T>
concept sample_sortable = sizeof(T) == 4 || sizeof(T) == 8;

// ---- Classification ----

// Entry i of a table of 2^Log keys, for every lane i of 'at'. Higher bits of i are
// ignored if the table fills at least one vector.
template<class T, int Log>
__m512i look_up(__m512i at, const T* table) {
    constexpr auto w = width<T>, size = std::size_t{1} << Log;
    if constexpr (size <= w) {
        const auto v = _mm512_load_si512(table);
        if constexpr (sizeof(T) == 4) return _mm512_permutexvar_epi32(at, v);
        else return _mm512_permutexvar_epi64(at, v);
    } else if constexpr (size == 2 * w) {
        const auto low = _mm512_load_si512(table), high = _mm512_load_si512(table + w);
        if constexpr (sizeof(T) == 4) return _mm512_permutex2var_epi32(low, at, high);
        else return _mm512_permutex2var_epi64(low, at, high);
    } else {
        const auto low = look_up<T, Log - 1>(at, table), high = look_up<T, Log - 1>(at, table + size / 2);
        if constexpr (sizeof(T) == 4)
            return _mm512_mask_blend_epi32(_mm512_test_epi32_mask(at, _mm512_set1_epi32(size / 2)), low, high);
        else return _mm512_mask_blend_epi64(_mm512_test_epi64_mask(at, _mm512_set1_epi64(size / 2)), low, high);
    }
}

// Splitters in sort order and as a search tree with the root at index 1 and the
// children of node i at 2i and 2i + 1. Leaf j holds keys after splitter j - 1 but
// not after splitter j. With 'equal' set, bucket 2j holds the keys of leaf j that
// come before splitter j and bucket 2j + 1 those equal to it. The last leaf has
// no splitter of its own and only uses bucket 2j + 1.
template<class O>
struct classifier {
    using T = typename O::key;
    alignas(64) T tree[1 << max_log_buckets];
    alignas(64) T sorted[1 << max_log_buckets];
    int log = 0;
    bool equal = false;

    std::size_t buckets() const { return std::size_t{1} << (log + equal); }
    bool finished(std::size_t bucket) const { return equal && bucket % 2 && bucket + 1 != buckets(); }

    // 'sample' is sorted and holds a multiple of 2^wanted keys.
    void build(const T* sample, std::size_t n, int wanted) {
        const auto step = n >> wanted;
        std::size_t unique = 0;
        equal = false;
        for (std::size_t i = step - 1; i + step < n; i += step) {
            if (unique && !O::before(sorted[unique - 1], sample[i])) equal = true;
            else sorted[unique++] = sample[i];
        }
        log = std::bit_width(unique);
        const auto leaves = std::size_t{1} << log;
        std::fill(sorted + unique, sorted + leaves, sorted[unique - 1]);
        std::fill(tree, tree + width<T>, sorted[0]);
        for (std::size_t node = 1, gap = leaves; node < leaves; node *= 2, gap /= 2)
            for (std::size_t i = 0; i < node; ++i) tree[node + i] = sorted[gap / 2 - 1 + i * gap];
    }

    template<int Level, int Log>
    __m512i descend(__m512i keys, __m512i node) const {
        if constexpr (Level == Log) return node;
        else {
            // The first levels share one vector, indexed by the node itself.
            constexpr bool shared = (std::size_t{2} << Level) <= width<T>;
            const auto splitter = look_up<T, Level>(node, tree + (shared ? 0 : std::size_t{1} << Level));
            const auto right = O::after(keys, splitter);
            const auto child = sizeof(T) == 4 ? _mm512_add_epi32(node, node) : _mm512_add_epi64(node, node);
            if constexpr (sizeof(T) == 4)
                return descend<Level + 1, Log>(keys, _mm512_mask_add_epi32(child, static_cast<__mmask16>(right), child, _mm512_set1_epi32(1)));
            else
                return descend<Level + 1, Log>(keys, _mm512_mask_add_epi64(child, static_cast<__mmask8>(right), child, _mm512_set1_epi64(1)));
        }
    }

    // The bucket of every key, as integers of the width of T.
    template<int Log, bool Equal>
    __m512i classify(__m512i keys) const {
        constexpr auto leaves = 1 << Log;
        using lane = std::conditional_t<sizeof(T) == 4, int, long long>;
        const auto root = broadcast(lane{1});
        const auto node = descend<0, Log>(keys, root);
        if constexpr (!Equal) {
            if constexpr (sizeof(T) == 4) return _mm512_sub_epi32(node, _mm512_set1_epi32(leaves));
            else return _mm512_sub_epi64(node, _mm512_set1_epi64(leaves));
        } else {
            // 2 * (node - leaves) + 1, less one for keys before the splitter.
            const auto leaf = leaves < static_cast<int>(width<T>) ? _mm512_xor_si512(node, broadcast(lane{leaves})) : node;
            const auto before = O::after(look_up<T, Log>(leaf, sorted), keys);
            if constexpr (sizeof(T) == 4) {
                const auto odd = _mm512_sub_epi32(_mm512_add_epi32(node, node), _mm512_set1_epi32(2 * leaves - 1));
                return _mm512_mask_sub_epi32(odd, static_cast<__mmask16>(before), odd, _mm512_set1_epi32(1));
            } else {
                const auto odd = _mm512_sub_epi64(_mm512_add_epi64(node, node), _mm512_set1_epi64(2 * leaves - 1));
                return _mm512_mask_sub_epi64(odd, static_cast<__mmask8>(before), odd, _mm512_set1_epi64(1));
            }
        }
    }

    // Call f with the tree depth and the use of equality buckets as constants.
    template<class F>
    decltype(auto) dispatch(F f) const {
        const auto with = [&]<int Log>(std::integral_constant<int, Log> depth) -> decltype(auto) {
            return equal ? f(depth, std::true_type{}) : f(depth, std::false_type{});
        };
        switch (log) {
        case 1: return with(std::integral_constant<int, 1>{});
        case 2: return with(std::integral_constant<int, 2>{});
        case 3: return with(std::integral_constant<int, 3>{});
        case 4: return with(std::integral_constant<int, 4>{});
        case 5: return with(std::integral_constant<int, 5>{});
        case 6: return with(std::integral_constant<int, 6>{});
        case 7: return with(std::integral_constant<int, 7>{});
        default: return with(std::integral_constant<int, 8>{});
        }
    }
};

// ---- Memory ----

// Everything one thread needs besides the keys. The buffers hold one block per
// bucket and are aligned to the block size, so a full one shows in its pointer.
template<class T>
struct workspace {
    struct release { void operator()(T* p) const { ::operator delete(p, std::align_val_t{block_bytes}); } };
    std::unique_ptr<T, release> memory;
    T* next[max_buckets];
    std::size_t written[max_buckets];
    alignas(64) T swap[2][block<T>];
    alignas(64) T overflow[block<T>];
    alignas(64) T base[buffer_size<T>];
    random_bits random;

    // Always room for the most buckets, because a later level may use more than the
    // first. Pages that stay untouched cost nothing.
    workspace() : memory(static_cast<T*>(::operator new(max_buckets * block_bytes, std::align_val_t{block_bytes}, std::nothrow))) {}
    T* buffer(std::size_t bucket) const { return memory.get() + bucket * block<T>; }
    std::size_t buffered(std::size_t bucket) const { return static_cast<std::size_t>(next[bucket] - buffer(bucket)); }
};

template<class T>
void copy_block(T* to, const T* from) { std::memcpy(to, from, block_bytes); }

// ---- Partitioning ----

// Oversampling as in the paper, 0.2 log n keys for each splitter.
template<class O>
void choose_splitters(const typename O::key* keys, std::size_t n, int log, classifier<O>& c, workspace<typename O::key>& work) {
    using T = typename O::key;
    const auto size = std::max<std::size_t>(4, std::bit_width(n) / 5) << log;
    alignas(64) T sample[(std::size_t{64} / 5) << max_log_buckets];
    for (std::size_t i = 0; i < size; ++i) {
        const auto r = work.random();
        sample[i] = keys[n >> 32 ? r % n : (r >> 32) * n >> 32];
    }
    if (size <= base_size<T>) sort_base<O>(sample, size);
    else quicksort<O>(sample, size, 2 * std::bit_width(size) + 4, work.base, work.random);
    c.build(sample, size, log);
}

// Local classification. Move keys into the buffer of their bucket and full
// buffers back to the front of the input. A key is read before its place can be
// overwritten, because all keys read so far are either buffered or written back.
// Returns the number of keys written back.
template<class O>
std::size_t distribute(const classifier<O>& c, typename O::key* keys, std::size_t n, workspace<typename O::key>& work) {
    using T = typename O::key;
    for (std::size_t i = 0; i < c.buckets(); ++i) {
        work.next[i] = work.buffer(i);
        work.written[i] = 0;
    }
    return c.dispatch([&](auto log, auto equal) {
        constexpr std::size_t batch = 256;
        alignas(64) std::uint16_t bucket[batch];
        T* out = keys;
        for (std::size_t i = 0; i < n; i += batch) {
            const auto m = std::min(batch, n - i);
            const T* const input = keys + i;
            for (std::size_t j = 0; j < m; j += O::lanes) {
                const auto v = m - j >= O::lanes ? _mm512_loadu_si512(input + j) : load_tail(input + j, active(m - j));
                const auto b = c.template classify<log(), equal()>(v);
                if constexpr (sizeof(T) == 4) _mm256_store_si256(reinterpret_cast<__m256i*>(bucket + j), _mm512_cvtepi32_epi16(b));
                else _mm_store_si128(reinterpret_cast<__m128i*>(bucket + j), _mm512_cvtepi64_epi16(b));
            }
            for (std::size_t j = 0; j < m; ++j) {
                const std::size_t b = bucket[j];
                T* p = work.next[b];
                *p++ = input[j];
                if (reinterpret_cast<std::uintptr_t>(p) % block_bytes == 0) [[unlikely]] {
                    p -= block<T>;
                    copy_block(out, p);
                    out += block<T>;
                    work.written[b] += block<T>;
                }
                work.next[b] = p;
            }
        }
        return static_cast<std::size_t>(out - keys);
    });
}

// Where the buckets lie. Bucket i ends up in [begin[i], begin[i + 1]) and its
// blocks are gathered from the first block boundary in that range onwards.
struct layout {
    std::size_t begin[max_buckets + 1];
    std::size_t end_of_blocks[max_buckets];
};

inline std::size_t round_up(std::size_t n, std::size_t step) { return (n + step - 1) / step * step; }

// Block permutation. 'filled' keys at the front are whole blocks of one bucket
// each. Bring every block to its bucket. The last block may stick out of the
// input and goes to work.overflow instead.
template<class O>
void permute(const classifier<O>& c, typename O::key* keys, std::size_t n, std::size_t filled, layout& at,
             workspace<typename O::key>& work) {
    using T = typename O::key;
    constexpr auto size = block<T>;
    const auto buckets = c.buckets();
    // Blocks in [write, read) are unprocessed.
    auto& write = at.end_of_blocks;
    std::size_t read[max_buckets];
    for (std::size_t i = 0; i < buckets; ++i) {
        write[i] = round_up(at.begin[i], size);
        read[i] = std::max(write[i], std::min(round_up(at.begin[i + 1], size), filled));
    }
    c.dispatch([&](auto log, auto equal) {
        const auto bucket_of = [&](const T* p) { // MSVC can't call log and equal in here.
            const auto b = _mm512_castsi512_si128(c.template classify<decltype(log)::value, decltype(equal)::value>(_mm512_loadu_si512(p)));
            return static_cast<std::size_t>(static_cast<unsigned>(_mm_cvtsi128_si32(b)));
        };
        T *held = work.swap[0], *spare = work.swap[1];
        for (std::size_t i = 0; i < buckets; ++i) {
            for (;;) {
                while (write[i] < read[i] && bucket_of(keys + write[i]) == i) write[i] += size;
                if (write[i] >= read[i]) break;
                read[i] -= size;
                copy_block(held, keys + read[i]);
                for (;;) {
                    const auto to = bucket_of(held);
                    auto place = write[to];
                    while (place < read[to] && bucket_of(keys + place) == to) place += size;
                    write[to] = place + size;
                    if (place >= read[to]) {
                        copy_block(place + size > n ? work.overflow : keys + place, held);
                        break;
                    }
                    copy_block(spare, keys + place);
                    copy_block(keys + place, held);
                    std::swap(held, spare);
                }
            }
        }
        return 0;
    });
}

// The keys in the last block of a bucket that belong into its head, because the
// block reaches into the next bucket.
template<class T>
std::pair<const T*, std::size_t> spill(const T* keys, std::size_t n, const layout& at, std::size_t bucket, const T* overflow) {
    const auto end = at.begin[bucket + 1], blocks_end = at.end_of_blocks[bucket];
    if (blocks_end <= end || blocks_end == round_up(at.begin[bucket], block<T>)) return {keys, 0};
    if (blocks_end > n) return {overflow + (end - (blocks_end - block<T>)), blocks_end - end};
    return {keys + end, blocks_end - end};
}

// Cleanup. Fill the gaps before and after the blocks of a bucket from its spill
// and the partial buffers of all 'threads' workspaces. Buckets must be completed
// from left to right, because the next one overwrites the spill.
template<class T>
void complete(T* keys, std::size_t n, const layout& at, std::size_t bucket, std::pair<const T*, std::size_t> spilled,
              const T* overflow, const std::unique_ptr<workspace<T>>* work, std::size_t threads) {
    const auto begin = at.begin[bucket], end = at.begin[bucket + 1];
    auto blocks = round_up(begin, block<T>), blocks_end = at.end_of_blocks[bucket];
    if (blocks == blocks_end) blocks = blocks_end = end;
    if (blocks_end > n) {
        const auto last = blocks_end - block<T>;
        std::memcpy(keys + last, overflow, (end - last) * sizeof(T));
    }
    auto to = begin;
    const auto put = [&](const T* from, std::size_t count) {
        if (to < blocks) {
            const auto m = std::min(count, blocks - to);
            std::memcpy(keys + to, from, m * sizeof(T));
            to += m;
            from += m;
            count -= m;
        }
        if (to == blocks) to = blocks_end;
        if (count) std::memcpy(keys + to, from, count * sizeof(T));
        to += count;
    };
    put(spilled.first, spilled.second);
    for (std::size_t i = 0; i < threads; ++i) put(work[i]->buffer(bucket), work[i]->buffered(bucket));
}

// ---- Recursion ----

// Ranges that fit in a typical level 2 cache go to the quicksort. A quicksort pass
// is cheap there, and more or smaller buckets were no faster. Buckets may be
// larger, since another level costs more than a few passes in level 3.
template<class T>
inline constexpr std::size_t quicksort_limit = (std::size_t{1} << 20) / sizeof(T);
template<class T>
inline constexpr std::size_t bucket_limit = 4 * quicksort_limit<T>;

// Aim for buckets of a quarter of the level 2 cache, but not at the price of
// another level. Otherwise split the levels evenly.
template<class T>
int log_buckets(std::size_t n) {
    const int wanted = std::bit_width(4 * n / quicksort_limit<T>);
    int levels = 1;
    for (auto m = n >> max_log_buckets; m > bucket_limit<T> / 2; m >>= max_log_buckets) ++levels;
    return std::clamp((wanted + levels - 1) / levels, 3, max_log_buckets);
}

template<class O>
void sort_leaf(typename O::key* keys, std::size_t n, workspace<typename O::key>& work) {
    if (n <= base_size<typename O::key>) sort_base<O>(keys, n);
    else quicksort<O>(keys, n, 2 * std::bit_width(n) + 2, work.base, work.random);
}

// One step up to the block permutation. Every bucket still needs 'complete'.
template<class O>
void split(typename O::key* keys, std::size_t n, int log, classifier<O>& c, layout& at, workspace<typename O::key>& work) {
    choose_splitters<O>(keys, n, log, c, work);
    const auto filled = distribute<O>(c, keys, n, work);
    at.begin[0] = 0;
    for (std::size_t i = 0; i < c.buckets(); ++i) at.begin[i + 1] = at.begin[i] + work.written[i] + work.buffered(i);
    permute<O>(c, keys, n, filled, at, work);
}

// 'depth' bounds the levels in case the samples keep missing large buckets.
template<class O>
void samplesort(typename O::key* keys, std::size_t n, int depth, const std::unique_ptr<workspace<typename O::key>>& work,
                std::size_t limit = bucket_limit<typename O::key>) {
    using T = typename O::key;
    if (n <= limit || depth == 0) return sort_leaf<O>(keys, n, *work);
    layout at;
    std::size_t buckets;
    bool finished[max_buckets];
    {
        classifier<O> c;
        split<O>(keys, n, log_buckets<T>(n), c, at, *work);
        buckets = c.buckets();
        for (std::size_t i = 0; i < buckets; ++i) finished[i] = c.finished(i);
    }
    // Small buckets are sorted while they are still in the cache. Large ones need
    // the buffers and have to wait.
    for (std::size_t i = 0; i < buckets; ++i) {
        complete<T>(keys, n, at, i, spill<T>(keys, n, at, i, work->overflow), work->overflow, &work, 1);
        const auto size = at.begin[i + 1] - at.begin[i];
        if (finished[i] || size > bucket_limit<T>) continue;
        sort_leaf<O>(keys + at.begin[i], size, *work);
        finished[i] = true;
    }
    for (std::size_t i = 0; i < buckets; ++i)
        if (!finished[i]) samplesort<O>(keys + at.begin[i], at.begin[i + 1] - at.begin[i], depth - 1, work);
}

inline int depth_limit(std::size_t n) { return 2 + std::bit_width(n) / 6; }

template<class O>
void sample_sort(typename O::key* keys, std::size_t n) {
    using T = typename O::key;
    if (n > quicksort_limit<T>) {
        const std::unique_ptr<workspace<T>> work(new (std::nothrow) workspace<T>);
        if (work && work->memory) return samplesort<O>(keys, n, depth_limit(n), work, quicksort_limit<T>);
    }
    vector_sort<O>(keys, n);
}

#endif // VIBES_SORT_AVX512
} // namespace vibes::detail::sorting
