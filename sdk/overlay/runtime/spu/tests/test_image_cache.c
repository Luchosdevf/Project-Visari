/* Compare task dispatch fingerprints after in-place mutations, replacement
 * and simultaneous lookups. Run with PS3_SPU_IMAGE_CACHE=1. */
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_workload.h"

static uint64_t expected(const uint8_t* data, size_t n)
{
    uint64_t hash = 1469598103934665603ULL;
    for (size_t i = 0; i < n; i++)
        hash = (hash ^ data[i]) * 1099511628211ULL;
    return hash;
}

static void* exercise(void* arg)
{
    const unsigned seed = (unsigned)(uintptr_t)arg;
    const size_t lengths[] = { 0, 4095, 4096, 8192, 104197, 262144, 262145 };
    uint8_t* p = malloc(262145);
    uint8_t* q = malloc(262145);
    assert(p && q);
    for (unsigned j = 0; j < sizeof lengths / sizeof *lengths; ++j) {
        size_t n = lengths[j];
        memset(p, 77, n);
        for (unsigned k = 0; k < 16; k++) {
            if (k && n)
                p[k == 1 ? 0 : k == 2 ? n-1 : (k*19391 + seed) % n] ^= (uint8_t)k;
            memcpy(q, p, n);
            uint64_t hash = expected(p, n);
            assert(spu_workload_fingerprint(p, n) == hash);
            assert(spu_workload_fingerprint(q, n) == hash);
            assert(spu_workload_fingerprint(p, n) == hash);
        }
    }
    free(q);
    free(p);
    return NULL;
}

int main(void)
{
    exercise(NULL);
    pthread_t threads[5];
    for (uintptr_t i = 0; i < 5; ++i)
        assert(!pthread_create(&threads[i], NULL, exercise, (void*)i));
    for (unsigned i = 0; i < 5; ++i)
        assert(!pthread_join(threads[i], NULL));
    puts("2016 SPU image fingerprint comparisons passed");
}
