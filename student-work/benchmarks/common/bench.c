#include <stdlib.h>

#include "bench.h"

volatile uint64_t sink;

uint64_t wl_hash_bytes(uint64_t h, const void *p, size_t n)
{
    const unsigned char *b = (const unsigned char *)p;
    size_t i;

    for (i = 0; i < n; i++)
        h = wl_hash(h, b[i]);
    return h;
}

void wl_fail(const char *msg)
{
    printf("FAIL: %s\n", msg);
    exit(3);
}

void *wl_malloc(size_t n)
{
    void *p = malloc(n);

    if (!p && n)
        wl_fail("out of memory");
    return p;
}

void *wl_calloc(size_t n, size_t size)
{
    void *p = calloc(n, size);

    if (!p && n && size)
        wl_fail("out of memory");
    return p;
}

void *wl_realloc(void *p, size_t n)
{
    void *q = realloc(p, n);

    if (!q && n)
        wl_fail("out of memory");
    return q;
}

void wl_start(const char *name)
{
    printf("%s\n", name);
    hpm_setup();
}

void wl_checksum(uint64_t ck)
{
#ifndef WL_HOST
    /* Whole-program totals since reset (setup included): what the RTL
     * simulation actually has to execute, for sizing workloads. */
    uint64_t c = rd_mcycle(), i = rd_minstret();

    printf("total cycles %lu instret %lu\n", (unsigned long)c, (unsigned long)i);
#endif
    printf("CHECKSUM,%lu\n", (unsigned long)ck);
}
