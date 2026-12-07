/* MiBench network/dijkstra workload (quick astar/mcf-style stand-in).
 *
 * Compiles the unmodified MiBench source (third_party/mibench-dijkstra,
 * llvm-test-suite copy) with its main() renamed. Instead of fopen/fscanf the
 * 100x100 adjacency matrix is parsed from the embedded input.dat during
 * setup. Path printing inside dijkstra() is compiled out so no HTIF console
 * traffic lands inside the measured phase.
 *
 * Working set: AdjMatrix (40 KiB, 2.5x the L1) scanned one row per dequeue,
 * plus a malloc'd linked-list queue that is walked to its tail on every
 * enqueue. MiBench "large" runs 100 queries; the default here is the first
 * 3 of them (DIJKSTRA_QUERIES), ~2.5M instructions each, for RTL simulation.
 */
#include <stdlib.h>

#include "bench.h"

#ifndef DIJKSTRA_INPUT
#error "DIJKSTRA_INPUT must name input.dat (set by the Makefile)"
#endif
#ifndef DIJKSTRA_QUERIES
#define DIJKSTRA_QUERIES 3
#endif

WL_INCBIN(wl_input, DIJKSTRA_INPUT);

/* Silence the upstream source's per-query output. */
#define printf(...) ((void)0)
#define fflush(f) ((void)0)
#define main mibench_dijkstra_main
#include "dijkstra.c"
#undef main
#undef fflush
#undef printf

static void load_matrix(void)
{
    const unsigned char *p = wl_input;
    int r, c;

    for (r = 0; r < NUM_NODES; r++) {
        for (c = 0; c < NUM_NODES; c++) {
            int v = 0, digits = 0;

            while (*p && (*p < '0' || *p > '9'))
                p++;
            while (*p >= '0' && *p <= '9') {
                v = v * 10 + (*p - '0');
                p++;
                digits++;
            }
            if (!digits)
                wl_fail("input.dat ended early");
            AdjMatrix[r][c] = v;
        }
    }
}

int main(void)
{
    uint64_t ck = 0;
    int q, j;

    wl_start("dijkstra");
    load_matrix();
    printf("queries %d\n", DIJKSTRA_QUERIES);

    {
        BENCH_BEGIN();
        /* Same query sequence as MiBench's main(). */
        for (q = 0, j = NUM_NODES / 2; q < DIJKSTRA_QUERIES; q++, j++) {
            j = j % NUM_NODES;
            dijkstra(q % NUM_NODES, j);
            ck = wl_hash(ck, (uint64_t)(uint32_t)rgnNodes[j].iDist);
            ck = wl_hash(ck, (uint64_t)(uint32_t)rgnNodes[j].iPrev);
        }
        BENCH_END("dijkstra");
    }

    if (qcount() != 0)
        wl_fail("queue not drained");
    wl_checksum(ck);
    return 0;
}
