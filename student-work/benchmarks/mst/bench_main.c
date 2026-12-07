/* Olden "mst" workload (stand-in for SPEC 429.mcf).
 *
 * Prim-style minimum spanning tree over a complete graph whose edge weights
 * live in one chained hash table per vertex. Each step walks the list of
 * remaining vertices and probes every vertex's hash table: pointer chasing
 * through vertex records, bucket arrays and hash entries scattered over a
 * multi-hundred-KiB heap, the same flavour of access as mcf's network
 * simplex over node/arc records.
 *
 * Unmodified Olden sources (third_party/olden/mst). main.c is included here
 * because ComputeMst() is static; its main() is renamed and graph
 * construction (MakeGraph) happens outside the measured phase.
 *
 * Sizing: MST_VERTICES. Memory is O(V^2): V = 256 gives ~1.6 MiB of hash
 * entries and bucket arrays.
 */
#include "bench.h"

#ifndef MST_VERTICES
#define MST_VERTICES 256
#endif

/* ComputeMst() prints two progress lines; keep them out of the phase. */
#define printf(...) ((void)0)
#define main olden_mst_main
#include "main.c"  /* third_party/olden/mst/main.c via -I */
#undef main
#undef printf

int main(void)
{
    Graph graph;
    int cost;

    wl_start("mst");
    printf("vertices %d\n", MST_VERTICES);

    graph = MakeGraph(MST_VERTICES, NumNodes);

    {
        BENCH_BEGIN();
        cost = ComputeMst(graph, NumNodes, MST_VERTICES);
        BENCH_END("mst");
    }

    printf("mst cost %d\n", cost);
    wl_checksum(wl_hash(0, (uint64_t)(uint32_t)cost));
    return 0;
}
