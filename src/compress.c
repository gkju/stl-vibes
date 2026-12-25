#include "api.h"
#include "zopfli.h"
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#ifdef V_TRACE
/* Single-threaded training binary only. */
static uint64_t histogram[257];
void v_record_runs(unsigned n) { ++histogram[n]; }
#endif

V_EXPORT int encode(const unsigned char* input, size_t n, unsigned char* out,
                    size_t capacity, int iterations, uint64_t* stats) {
    unsigned char* encoded = NULL;
    size_t bytes = 0;
    ZopfliOptions options;
    ZopfliInitOptions(&options);
    options.numiterations = iterations;
    options.blocksplitting = 0;
#ifdef V_TRACE
    memset(histogram, 0, sizeof histogram);
#endif
    ZopfliCompress(&options, ZOPFLI_FORMAT_ZLIB, input, n, &encoded, &bytes);
    if (bytes > capacity || bytes > INT32_MAX) { free(encoded); return -1; }
    memcpy(out, encoded, bytes);
    free(encoded);
#ifdef V_TRACE
    if (stats) memcpy(stats, histogram, sizeof histogram);
#else
    (void)stats;
#endif
    return (int)bytes;
}
