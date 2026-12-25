#include "api.h"
#include <algorithm>
#include <cassert>
#include <complex>
#include <cstdint>
#include <cstring>
#include <limits>
#include <stdexcept>
#include <vector>

// Type names needed by unrelated, uninstantiated parts of the upstream headers.
// The sole instantiated CSR type pair is signed int32, binary64.
using npy_intp = std::ptrdiff_t;
constexpr auto NPY_MAX_INTP = std::numeric_limits<npy_intp>::max();
using npy_cfloat_wrapper = std::complex<float>;
using npy_cdouble_wrapper = std::complex<double>;
using npy_clongdouble_wrapper = std::complex<long double>;
#include <csr.h>

#if (defined(__GNUC__) || defined(__clang__)) && defined(__x86_64__) && !defined(V_NO_SIMD)
#include <immintrin.h>
#define V_SIMD 1
#endif

namespace {
constexpr int limit = 32;
struct Pattern {
    int index[limit];
    bool valid = false;
    int misses = 0, skip = 0;
    // The table is untrusted. A strict order check alone would miss a dropped
    // element if the predictor could read outside the row.
    void load(int n, const int* src) {
        if (src[0] == -1) return;
        uint32_t seen = 0;
        for (int i = 0; i < n; ++i) {
            unsigned k = src[i];
            if (k >= unsigned(n) || (seen & (1u << k))) return;
            seen |= 1u << k;
            index[i] = k;
        }
        valid = true;
    }
};

inline bool scalar(int n, int* j, double* x, const int* order) {
    if (n < 2 || n > limit) return false;
    int sorted[limit];
    double values[limit];
    sorted[0] = j[order[0]];
    for (int i = 1; i < n; ++i) {
        sorted[i] = j[order[i]];
        if (sorted[i-1] >= sorted[i]) return false;
    }
    for (int i = 0; i < n; ++i) values[i] = x[order[i]];
    std::memcpy(j, sorted, n*sizeof(int));
    std::memcpy(x, values, n*sizeof(double));
    return true;
}

#ifdef V_SIMD
// Up to 16 int32 keys and two vectors of 8 doubles. No overreads even for
// the last row. Read both halves before committing either one.
__attribute__((target("avx512f")))
bool vector16(int n, int* j, double* x, const int* order) {
    const __mmask16 active = (1u << n) - 1;
    auto perm = _mm512_maskz_loadu_epi32(active, order);
    auto keys = _mm512_maskz_loadu_epi32(active, j);
    auto sorted = _mm512_maskz_permutexvar_epi32(active, perm, keys);
    auto prev = _mm512_alignr_epi32(sorted, sorted, 15);
    if (_mm512_mask_cmp_epi32_mask(active & ~1u, prev, sorted, _MM_CMPINT_GE))
        return false;
    auto a = _mm512_maskz_loadu_pd(active & 255, x);
    auto b = n > 8 ? _mm512_maskz_loadu_pd(active >> 8, x + 8) : _mm512_setzero_pd();
    auto lo = _mm512_cvtepi32_epi64(_mm512_castsi512_si256(perm));
    auto left = _mm512_permutex2var_pd(a, lo, b);
    _mm512_mask_storeu_epi32(j, active, sorted);
    _mm512_mask_storeu_pd(x, active & 255, left);
    if (n > 8) {
        auto hi = _mm512_cvtepi32_epi64(_mm512_extracti64x4_epi64(perm, 1));
        _mm512_mask_storeu_pd(x + 8, active >> 8, _mm512_permutex2var_pd(a, hi, b));
    }
    return true;
}
#endif

// Insertion on a private copy. Refuse duplicates so SciPy's precise
// (unstable) tie order remains the same as the matched reference build.
inline bool insertion(int n, int* j, double* x) {
    if (n > 16) return false;
    int tmp[16];
    double val[16];
    for (int i = 0; i < n; ++i) {
        int k = i;
        while (k && j[i] < tmp[k-1]) {
            tmp[k] = tmp[k-1]; val[k] = val[k-1]; --k;
        }
        if (k && tmp[k-1] == j[i]) return false;
        tmp[k] = j[i]; val[k] = x[i];
    }
    std::memcpy(j, tmp, n*sizeof(int));
    std::memcpy(x, val, n*sizeof(double));
    return true;
}

enum Method { Upstream, Insertion, Offline, Vector, Online, Gated };
template<Method method, bool trace>
struct Policy {
    static constexpr bool online = method == Online || method == Gated;
    Pattern patterns[limit+1];
    uint64_t* stats;
    Policy(const int* table, uint64_t* s) : stats(s) {
        if constexpr (method == Offline || method == Vector)
            for (int n = 2; n <= limit; ++n) patterns[n].load(n, table + n*limit);
    }
    bool operator()(int n, int* j, double* x) {
        if (n < 2) return true;
        if constexpr (method == Insertion) return insertion(n, j, x);
        if (n > limit) return false;
        auto& p = patterns[n];
        if constexpr (method == Gated) {
            if (p.skip) { --p.skip; return false; }
        }
        if (p.valid) {
            if constexpr (trace) ++stats[0];
            bool ok;
#ifdef V_SIMD
            if (method == Vector && n <= 16) {
                if constexpr (trace) ++stats[3];
                ok = vector16(n, j, x, p.index);
            } else
#endif
                ok = scalar(n, j, x, p.index);
            if (ok) {
                if constexpr (trace) ++stats[1];
                if constexpr (method == Gated) p.misses = 0;
                return true;
            }
        }
        if constexpr (online) {
            if constexpr (method == Gated) {
                if (++p.misses == 4) {
                    p.misses = 0;
                    p.skip = 32;
                    return false;
                }
            }
            if constexpr (trace) ++stats[2];
            std::iota(p.index, p.index+n, 0);
            std::sort(p.index, p.index+n, [j](int a, int b){ return j[a] < j[b]; });
            p.valid = scalar(n, j, x, p.index);
            return p.valid;
        }
        return false;
    }
};

template<Method method>
void run(int n, const int* ap, int* aj, double* ax, const int* table, uint64_t* stats) {
    if (stats) {
        Policy<method, true> policy(table, stats);
        csr_sort_indices(n, ap, aj, ax, policy);
    } else {
        Policy<method, false> policy(table, nullptr);
        csr_sort_indices(n, ap, aj, ax, policy);
    }
}
} // namespace

extern "C" V_EXPORT int has_vector() {
#ifdef V_SIMD
    return !!__builtin_cpu_supports("avx512f");
#else
    return 0;
#endif
}

extern "C" V_EXPORT int sort_csr(int method, int n, const int* ap, int* aj, double* ax,
                                 const int* table, uint64_t* stats) noexcept {
    static_assert(sizeof(int) == 4 && sizeof(double) == 8);
    try {
        if (stats) std::fill_n(stats, 4, 0);
        if ((method == Offline || method == Vector) && !table) return -1;
        if (method == Vector && !has_vector()) method = Offline;
        switch (method) {
            case Upstream: csr_sort_indices(n, ap, aj, ax); break;
            case Insertion: run<Insertion>(n, ap, aj, ax, table, stats); break;
            case Offline: run<Offline>(n, ap, aj, ax, table, stats); break;
            case Vector: run<Vector>(n, ap, aj, ax, table, stats); break;
            case Online: run<Online>(n, ap, aj, ax, table, stats); break;
            case Gated: run<Gated>(n, ap, aj, ax, table, stats); break;
            default: return -1;
        }
        return 0;
    } catch (...) { return -2; }
}
