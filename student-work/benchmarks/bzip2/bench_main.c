/* bzip2 workload (stand-in for SPEC 401.bzip2).
 *
 * Unmodified libbzip2 (third_party/bzip2) compresses and then decompresses an
 * embedded text buffer entirely in memory. The input is real C source text
 * (the vendored Lua sources), truncated to BZIP2_BYTES by the Makefile.
 *
 * Phases:
 *   compress    BZ2_bzBuffToBuffCompress, block size 100k (level 1). The
 *               Burrows-Wheeler sort (blocksort.c) dominates: a 256 KiB
 *               ftab plus ~400 KiB of block/suffix arrays, irregular access.
 *   decompress  BZ2_bzBuffToBuffDecompress (small = 0): a 400 KiB tt[]
 *               array walked by the inverse BWT, i.e. pointer chasing.
 *
 * The checksum covers the compressed stream, and the run fails if the
 * round trip does not reproduce the input exactly.
 */
#include <string.h>

#include "bench.h"
#include "bzlib.h"

#ifndef BZIP2_INPUT
#error "BZIP2_INPUT must name the input file (set by the Makefile)"
#endif

WL_INCBIN(wl_input, BZIP2_INPUT);

/* Required by libbzip2 when built with BZ_NO_STDIO. */
void bz_internal_error(int errcode)
{
    printf("bzip2 internal error %d\n", errcode);
    wl_fail("bz_internal_error");
}

int main(void)
{
    unsigned int in_len = (unsigned int)(wl_input_end - wl_input);
    unsigned int cap = in_len + in_len / 100u + 600u;   /* bzlib's bound */
    unsigned int comp_len = cap;
    unsigned int out_len = in_len;
    char *src = wl_malloc(in_len);
    char *comp = wl_malloc(cap);
    char *out = wl_malloc(in_len);
    uint64_t ck;
    int rc;

    wl_start("bzip2");
    printf("input bytes %u\n", in_len);

    /* Copy to the heap so the source is ordinary writable data, as it would
     * be after reading a file. */
    memcpy(src, wl_input, in_len);

    {
        BENCH_BEGIN();
        rc = BZ2_bzBuffToBuffCompress(comp, &comp_len, src, in_len, 1, 0, 30);
        BENCH_END("compress");
    }
    if (rc != BZ_OK)
        wl_fail("compress");

    {
        BENCH_BEGIN();
        rc = BZ2_bzBuffToBuffDecompress(out, &out_len, comp, comp_len, 0, 0);
        BENCH_END("decompress");
    }
    if (rc != BZ_OK)
        wl_fail("decompress");
    if (out_len != in_len || memcmp(out, src, in_len) != 0)
        wl_fail("round trip mismatch");

    printf("compressed bytes %u\n", comp_len);
    ck = wl_hash(0, comp_len);
    ck = wl_hash_bytes(ck, comp, comp_len);
    wl_checksum(ck);
    return 0;
}
