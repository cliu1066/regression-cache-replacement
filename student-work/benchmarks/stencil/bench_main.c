/* PolyBench/C stencil workload (stand-in for SPEC 470.lbm). A CONTROL case.
 *
 * Runs three unmodified PolyBench 4.2.1 stencils back to back, each as its own
 * phase: jacobi-2d, heat-3d and fdtd-2d. Each pb_<kernel>.c wrapper sets the
 * problem size, includes pb_int.h (integer data, course timer hooks) and then
 * the unmodified upstream kernel file with main() renamed.
 *
 * Like lbm, these sweep regular grids several times larger than the L1, so
 * reuse is mostly between neighbouring rows/planes and the stream itself is
 * not reused before eviction. Expect LRU, Random and the learned policies to
 * land close together; the point of this workload is to show a learned
 * policy does not lose on scan-like traffic.
 *
 * Sizes are set in the wrappers, overridable from make (defaults: jacobi-2d N=90 -> 2 x 32 KiB,
 * heat-3d N=24 -> 2 x 54 KiB, fdtd-2d 64 x 64 -> 3 x 16 KiB).
 */
#include <stdlib.h>
#include <string.h>

#include "bench.h"

int pb_jacobi_2d_main(int argc, char **argv);
int pb_heat_3d_main(int argc, char **argv);
int pb_fdtd_2d_main(int argc, char **argv);

/* ---- polybench.c replacement: allocation registry ---------------------- */

#define PB_MAX_ARRAYS 8

static struct { void *p; size_t n; } pb_arrays[PB_MAX_ARRAYS];
static int pb_narrays;
static uint64_t pb_ck;

void *polybench_alloc_data(unsigned long long int n, int elt_size)
{
    size_t bytes = (size_t)n * (size_t)elt_size;
    void *p = wl_malloc(bytes);

    if (pb_narrays == PB_MAX_ARRAYS)
        wl_fail("too many PolyBench arrays");
    pb_arrays[pb_narrays].p = p;
    pb_arrays[pb_narrays].n = bytes;
    pb_narrays++;
    return p;
}

void polybench_free_data(void *ptr)
{
    free(ptr);
}

void polybench_flush_cache(void) { }
void polybench_prepare_instruments(void) { }

/* Called right after each kernel's measured phase: fold every array the
 * kernel allocated (inputs and outputs) into the running checksum. */
void pb_checksum_arrays(void)
{
    int i;

    for (i = 0; i < pb_narrays; i++)
        pb_ck = wl_hash_bytes(wl_hash(pb_ck, pb_arrays[i].n),
                              pb_arrays[i].p, pb_arrays[i].n);
    pb_narrays = 0;
}

int main(void)
{
    /* argc = 0 keeps PolyBench's print_array() (the argc > 42 trick) off. */
    char *argv[] = { "stencil", NULL };

    wl_start("stencil");

    pb_jacobi_2d_main(0, argv);
    pb_heat_3d_main(0, argv);
    pb_fdtd_2d_main(0, argv);

    wl_checksum(pb_ck);
    return 0;
}
