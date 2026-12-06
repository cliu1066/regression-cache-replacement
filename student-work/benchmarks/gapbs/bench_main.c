/* GAPBS BFS + SSSP workload (stand-in for SPEC 429.mcf).
 *
 * A single-threaded C port of the GAP Benchmark Suite kernels
 * (https://github.com/sbeamer/gapbs, BSD licence in third_party/gapbs):
 *   - graph:  GAPBS's Kronecker/R-MAT generator (A=0.57, B=C=0.19), seeded
 *             per 2^18-edge block with mt19937 exactly as generator.h does,
 *             symmetrised and "squished" (sorted, de-duplicated, no
 *             self-loops) into CSR like builder.h;
 *   - bfs:    direction-optimising BFS (bfs.cc DOBFS, alpha 15, beta 18)
 *             with a sliding queue for top-down and bitmaps for bottom-up;
 *   - sssp:   delta-stepping (sssp.cc DeltaStep, delta 1, bin threshold
 *             1000) on the same graph with uniform weights in [1, 255].
 * Differences from upstream: no OpenMP, C instead of C++, and the ID
 * permutation and source picker use plain Fisher-Yates / modulo draws
 * instead of libstdc++'s distribution algorithms, so vertex numbering (not
 * the graph's statistics) differs from a native GAPBS run.
 *
 * Graph construction is not simulated: the Makefile builds this file with
 * -DGAPBS_GEN as a host tool (gapbs-gen) that writes the CSR graph to a
 * file, which the benchmark embeds (WL_INCBIN) and uses in place, read-only.
 * Building it on the core took ~10x the instructions of the kernels.
 * Results are verified only in the host build (WL_HOST), to save simulation
 * time; on the target the checksum must match the host's.
 *
 * Sizing: GAPBS_SCALE (2^scale vertices), GAPBS_DEGREE (generated edges per
 * vertex before symmetrising), GAPBS_BFS_TRIALS, GAPBS_SSSP_TRIALS.
 */
#include <stdlib.h>
#include <string.h>

#include "bench.h"

#ifndef GAPBS_SCALE
#define GAPBS_SCALE 12
#endif
#ifndef GAPBS_DEGREE
#define GAPBS_DEGREE 8
#endif
#ifndef GAPBS_BFS_TRIALS
#define GAPBS_BFS_TRIALS 4
#endif
#ifndef GAPBS_SSSP_TRIALS
#define GAPBS_SSSP_TRIALS 2
#endif

typedef int32_t NodeID;
typedef int32_t WeightT;
typedef int64_t SGOffset;

static const int64_t kRandSeed = 27491095;       /* util.h */
static const int64_t kBlockSize = 1 << 18;       /* generator.h */
#define kDistInf (INT32_MAX / 2)                 /* sssp.cc */
#define kBinSizeThreshold 1000                   /* sssp.cc */

/* ---- std::mt19937 ------------------------------------------------------- */

typedef struct { uint32_t mt[624]; int i; } mt19937;

static void mt_seed(mt19937 *m, uint32_t s)
{
    int i;

    m->mt[0] = s;
    for (i = 1; i < 624; i++)
        m->mt[i] = 1812433253u * (m->mt[i - 1] ^ (m->mt[i - 1] >> 30)) + (uint32_t)i;
    m->i = 624;
}

static uint32_t mt_next(mt19937 *m)
{
    uint32_t y;

    if (m->i >= 624) {
        int k;

        for (k = 0; k < 624; k++) {
            y = (m->mt[k] & 0x80000000u) | (m->mt[(k + 1) % 624] & 0x7fffffffu);
            m->mt[k] = m->mt[(k + 397) % 624] ^ (y >> 1) ^ ((y & 1u) ? 0x9908b0dfu : 0u);
        }
        m->i = 0;
    }
    y = m->mt[m->i++];
    y ^= y >> 11;
    y ^= (y << 7) & 0x9d2c5680u;
    y ^= (y << 15) & 0xefc60000u;
    y ^= y >> 18;
    return y;
}

typedef struct { NodeID v; WeightT w; } WNode;

typedef struct {
    int64_t n;            /* vertices */
    int64_t m;            /* directed edges (2x undirected) */
    SGOffset *index;      /* n + 1 offsets */
    NodeID *neigh;        /* unweighted adjacency, for BFS */
    WNode *wneigh;        /* weighted adjacency, for SSSP */
} Graph;

/* Graph file: a 64-byte header {magic, n, m, scale, degree, 0...}, then
 * index[n+1] (int64), neigh[m] (int32, padded to 8 bytes), wneigh[m]. */
#define GAPBS_MAGIC 0x3147524753504147ull       /* "GAPSGRG1" */

#ifdef GAPBS_GEN
/* ---- graph construction: host-side generator (gapbs-gen) --------------- */

typedef struct { NodeID u, v; WeightT w; } Edge;

static Edge *make_rmat_el(int scale, int64_t num_edges)
{
    /* generator.h: A = 0.57*max, B = C = 0.19*max (folded at compile time) */
    const uint32_t A = (uint32_t)(0.57 * 4294967295.0);
    const uint32_t B = (uint32_t)(0.19 * 4294967295.0);
    const uint32_t C = (uint32_t)(0.19 * 4294967295.0);
    int64_t num_nodes = (int64_t)1 << scale;
    Edge *el = wl_malloc((size_t)num_edges * sizeof(Edge));
    NodeID *perm = wl_malloc((size_t)num_nodes * sizeof(NodeID));
    mt19937 *rng = wl_malloc(sizeof(mt19937));
    int64_t block, e, n;

    for (block = 0; block < num_edges; block += kBlockSize) {
        mt_seed(rng, (uint32_t)(kRandSeed + block / kBlockSize));
        for (e = block; e < num_edges && e < block + kBlockSize; e++) {
            NodeID src = 0, dst = 0;
            int depth;

            for (depth = 0; depth < scale; depth++) {
                uint32_t rand_point = mt_next(rng);

                src <<= 1;
                dst <<= 1;
                if (rand_point < A + B) {
                    if (rand_point > A)
                        dst++;
                } else {
                    src++;
                    if (rand_point > A + B + C)
                        dst++;
                }
            }
            el[e].u = src;
            el[e].v = dst;
        }
    }

    /* PermuteIDs: shuffle vertex IDs so high-degree vertices are spread. */
    for (n = 0; n < num_nodes; n++)
        perm[n] = (NodeID)n;
    mt_seed(rng, (uint32_t)kRandSeed);
    for (n = num_nodes - 1; n > 0; n--) {
        NodeID j = (NodeID)(mt_next(rng) % (uint32_t)(n + 1));
        NodeID t = perm[n];

        perm[n] = perm[j];
        perm[j] = t;
    }
    for (e = 0; e < num_edges; e++) {
        el[e].u = perm[el[e].u];
        el[e].v = perm[el[e].v];
    }

    /* InsertWeights: uniform in [1, 255], block-seeded like generator.h. */
    for (block = 0; block < num_edges; block += kBlockSize) {
        mt_seed(rng, (uint32_t)(kRandSeed + block / kBlockSize));
        for (e = block; e < num_edges && e < block + kBlockSize; e++)
            el[e].w = (WeightT)(mt_next(rng) % 255u) + 1;
    }

    free(rng);
    free(perm);
    return el;
}

/* Order by neighbour, then weight, like GAPBS's NodeWeight::operator<. A
 * total order also makes the result independent of the libc's qsort. */
static int cmp_wnode(const void *a, const void *b)
{
    const WNode *x = a, *y = b;

    if (x->v != y->v)
        return (x->v > y->v) - (x->v < y->v);
    return (x->w > y->w) - (x->w < y->w);
}

/* Symmetrise, then squish: sort each neighbourhood, drop duplicate
 * neighbours (keeping the lightest edge) and self-loops. */
static void build_graph(Graph *g, int scale, int degree)
{
    int64_t n = (int64_t)1 << scale;
    int64_t num_edges = n * degree;
    Edge *el = make_rmat_el(scale, num_edges);
    SGOffset *deg = wl_calloc((size_t)n + 1, sizeof(SGOffset));
    SGOffset *pos;
    WNode *raw;
    int64_t e, u, out = 0;

    for (e = 0; e < num_edges; e++) {
        deg[el[e].u]++;
        deg[el[e].v]++;
    }
    pos = wl_malloc(((size_t)n + 1) * sizeof(SGOffset));
    pos[0] = 0;
    for (u = 0; u < n; u++)
        pos[u + 1] = pos[u] + deg[u];
    raw = wl_malloc((size_t)pos[n] * sizeof(WNode));
    memset(deg, 0, ((size_t)n + 1) * sizeof(SGOffset));
    for (e = 0; e < num_edges; e++) {
        NodeID a = el[e].u, b = el[e].v;

        raw[pos[a] + deg[a]].v = b;
        raw[pos[a] + deg[a]++].w = el[e].w;
        raw[pos[b] + deg[b]].v = a;
        raw[pos[b] + deg[b]++].w = el[e].w;
    }
    free(el);

    g->n = n;
    g->index = wl_malloc(((size_t)n + 1) * sizeof(SGOffset));
    for (u = 0; u < n; u++) {
        WNode *s = raw + pos[u];
        int64_t k, len = pos[u + 1] - pos[u];

        qsort(s, (size_t)len, sizeof(WNode), cmp_wnode);
        g->index[u] = out;
        for (k = 0; k < len; k++) {
            if (s[k].v == (NodeID)u)
                continue;
            if (out > g->index[u] && raw[out - 1].v == s[k].v)
                continue;
            raw[out++] = s[k];          /* compacts in place: out <= pos[u]+k */
        }
    }
    g->index[n] = out;
    g->m = out;

    /* Separate, contiguous arrays for the two kernels, as GAPBS has two
     * different graph types (Graph and WGraph). */
    g->neigh = wl_malloc((size_t)out * sizeof(NodeID));
    g->wneigh = wl_malloc((size_t)out * sizeof(WNode));
    for (e = 0; e < out; e++) {
        g->neigh[e] = raw[e].v;
        g->wneigh[e] = raw[e];
    }
    free(raw);
    free(pos);
    free(deg);
}

static void put(FILE *f, const void *p, size_t n)
{
    static const char zero[8];

    if (fwrite(p, 1, n, f) != n || fwrite(zero, 1, (8 - n % 8) % 8, f) != (8 - n % 8) % 8)
        wl_fail("write");
}

int main(int argc, char **argv)
{
    Graph g;
    uint64_t hdr[8] = { GAPBS_MAGIC, 0, 0, GAPBS_SCALE, GAPBS_DEGREE, 0, 0, 0 };
    FILE *f;

    if (argc != 2)
        wl_fail("usage: gapbs-gen OUTPUT");
    build_graph(&g, GAPBS_SCALE, GAPBS_DEGREE);
    hdr[1] = (uint64_t)g.n;
    hdr[2] = (uint64_t)g.m;
    f = fopen(argv[1], "wb");
    if (!f)
        wl_fail("open output");
    put(f, hdr, sizeof(hdr));
    put(f, g.index, ((size_t)g.n + 1) * sizeof(SGOffset));
    put(f, g.neigh, (size_t)g.m * sizeof(NodeID));
    put(f, g.wneigh, (size_t)g.m * sizeof(WNode));
    if (fclose(f) != 0)
        wl_fail("close output");
    printf("scale %d degree %d: %ld vertices, %ld directed edges -> %s\n",
           GAPBS_SCALE, GAPBS_DEGREE, (long)g.n, (long)g.m, argv[1]);
    return 0;
}

#else /* !GAPBS_GEN: the benchmark ----------------------------------------- */

#ifndef GAPBS_GRAPH
#error "GAPBS_GRAPH must name the graph file made by gapbs-gen (set by the Makefile)"
#endif
WL_INCBIN(wl_graph, GAPBS_GRAPH);

/* Point the CSR arrays at the embedded, read-only graph. */
static void load_graph(Graph *g)
{
    const uint64_t *hdr = (const uint64_t *)wl_graph;
    const unsigned char *p = wl_graph + 64;

    if (hdr[0] != GAPBS_MAGIC || hdr[3] != GAPBS_SCALE || hdr[4] != GAPBS_DEGREE)
        wl_fail("embedded graph does not match GAPBS_SCALE/GAPBS_DEGREE");
    g->n = (int64_t)hdr[1];
    g->m = (int64_t)hdr[2];
    g->index = (SGOffset *)p;
    p += ((size_t)g->n + 1) * sizeof(SGOffset);
    g->neigh = (NodeID *)p;
    p += ((size_t)g->m * sizeof(NodeID) + 7) & ~(size_t)7;
    g->wneigh = (WNode *)p;
}

static inline int64_t out_degree(const Graph *g, NodeID u)
{
    return g->index[u + 1] - g->index[u];
}

/* ---- bfs.cc ------------------------------------------------------------ */

typedef struct {        /* SlidingQueue */
    NodeID *shared;
    int64_t in, out_start, out_end;
} SQueue;

static inline void sq_push(SQueue *q, NodeID v) { q->shared[q->in++] = v; }
static inline void sq_slide(SQueue *q) { q->out_start = q->out_end; q->out_end = q->in; }
static inline int sq_empty(const SQueue *q) { return q->out_start == q->out_end; }
static inline int64_t sq_size(const SQueue *q) { return q->out_end - q->out_start; }

#define BM_WORDS(n) (((n) + 63) / 64)
static inline void bm_set(uint64_t *b, int64_t i) { b[i >> 6] |= (uint64_t)1 << (i & 63); }
static inline int bm_get(const uint64_t *b, int64_t i) { return (int)((b[i >> 6] >> (i & 63)) & 1u); }

static int64_t bu_step(const Graph *g, NodeID *parent, const uint64_t *front,
                       uint64_t *next)
{
    int64_t awake = 0, u, k;

    memset(next, 0, BM_WORDS(g->n) * sizeof(uint64_t));
    for (u = 0; u < g->n; u++) {
        if (parent[u] < 0) {
            for (k = g->index[u]; k < g->index[u + 1]; k++) {
                NodeID v = g->neigh[k];

                if (bm_get(front, v)) {
                    parent[u] = v;
                    awake++;
                    bm_set(next, u);
                    break;
                }
            }
        }
    }
    return awake;
}

static int64_t td_step(const Graph *g, NodeID *parent, SQueue *q)
{
    int64_t scout = 0, i, k;

    for (i = q->out_start; i < q->out_end; i++) {
        NodeID u = q->shared[i];

        for (k = g->index[u]; k < g->index[u + 1]; k++) {
            NodeID v = g->neigh[k];
            NodeID curr = parent[v];

            if (curr < 0) {
                parent[v] = u;
                sq_push(q, v);
                scout += -curr;
            }
        }
    }
    return scout;
}

static void dobfs(const Graph *g, NodeID source, NodeID *parent, SQueue *q,
                  uint64_t *front, uint64_t *curr)
{
    const int alpha = 15, beta = 18;
    int64_t n, edges_to_check = g->m, scout;

    for (n = 0; n < g->n; n++)          /* InitParent */
        parent[n] = out_degree(g, (NodeID)n) != 0 ? -(NodeID)out_degree(g, (NodeID)n) : -1;
    parent[source] = source;
    q->in = q->out_start = q->out_end = 0;
    sq_push(q, source);
    sq_slide(q);
    memset(curr, 0, BM_WORDS(g->n) * sizeof(uint64_t));
    memset(front, 0, BM_WORDS(g->n) * sizeof(uint64_t));
    scout = out_degree(g, source);

    while (!sq_empty(q)) {
        if (scout > edges_to_check / alpha) {
            int64_t awake, old_awake, i;

            for (i = q->out_start; i < q->out_end; i++)   /* QueueToBitmap */
                bm_set(front, q->shared[i]);
            awake = sq_size(q);
            sq_slide(q);
            do {
                uint64_t *t;

                old_awake = awake;
                awake = bu_step(g, parent, front, curr);
                t = front; front = curr; curr = t;
            } while (awake >= old_awake || awake > g->n / beta);
            for (n = 0; n < g->n; n++)                     /* BitmapToQueue */
                if (bm_get(front, n))
                    sq_push(q, (NodeID)n);
            sq_slide(q);
            scout = 1;
        } else {
            edges_to_check -= scout;
            scout = td_step(g, parent, q);
            sq_slide(q);
        }
    }
    for (n = 0; n < g->n; n++)
        if (parent[n] < -1)
            parent[n] = -1;
}

/* ---- sssp.cc ----------------------------------------------------------- */

typedef struct { NodeID *v; size_t len, cap; } Bin;

static void bin_push(Bin *b, NodeID v)
{
    if (b->len == b->cap) {
        b->cap = b->cap ? b->cap * 2 : 16;
        b->v = wl_realloc(b->v, b->cap * sizeof(NodeID));
    }
    b->v[b->len++] = v;
}

typedef struct { Bin *bins; size_t n, cap; } Bins;

static Bin *bins_at(Bins *bs, size_t i)
{
    if (i >= bs->n) {
        if (i >= bs->cap) {
            size_t c = bs->cap ? bs->cap : 64;

            while (c <= i)
                c *= 2;
            bs->bins = wl_realloc(bs->bins, c * sizeof(Bin));
            memset(bs->bins + bs->cap, 0, (c - bs->cap) * sizeof(Bin));
            bs->cap = c;
        }
        bs->n = i + 1;
    }
    return &bs->bins[i];
}

static void relax_edges(const Graph *g, NodeID u, WeightT delta,
                        WeightT *dist, Bins *bins)
{
    int64_t k;

    for (k = g->index[u]; k < g->index[u + 1]; k++) {
        WNode wn = g->wneigh[k];
        WeightT new_dist = dist[u] + wn.w;

        if (new_dist < dist[wn.v]) {
            dist[wn.v] = new_dist;
            bin_push(bins_at(bins, (size_t)(new_dist / delta)), wn.v);
        }
    }
}

static void delta_step(const Graph *g, NodeID source, WeightT delta,
                       WeightT *dist, NodeID *frontier, Bins *bins,
                       Bin *scratch)
{
    size_t curr_bin = 0, tail = 1, i;
    int64_t n;

    for (n = 0; n < g->n; n++)
        dist[n] = kDistInf;
    dist[source] = 0;
    frontier[0] = source;
    bins->n = 0;

    for (;;) {
        size_t next_bin = SIZE_MAX;

        for (i = 0; i < tail; i++) {
            NodeID u = frontier[i];

            if (dist[u] >= delta * (WeightT)curr_bin)
                relax_edges(g, u, delta, dist, bins);
        }
        while (curr_bin < bins->n && bins->bins[curr_bin].len != 0 &&
               bins->bins[curr_bin].len < kBinSizeThreshold) {
            Bin *b = &bins->bins[curr_bin];

            scratch->len = 0;
            for (i = 0; i < b->len; i++)
                bin_push(scratch, b->v[i]);
            b->len = 0;
            for (i = 0; i < scratch->len; i++)
                relax_edges(g, scratch->v[i], delta, dist, bins);
        }
        for (i = curr_bin; i < bins->n; i++) {
            if (bins->bins[i].len != 0) {
                next_bin = i;
                break;
            }
        }
        if (next_bin == SIZE_MAX)
            break;
        tail = bins->bins[next_bin].len;
        memcpy(frontier, bins->bins[next_bin].v, tail * sizeof(NodeID));
        bins->bins[next_bin].len = 0;
        curr_bin = next_bin;
    }
}

/* ---- host-only verification ------------------------------------------- */

#ifdef WL_HOST
static void verify_bfs(const Graph *g, NodeID src, const NodeID *parent)
{
    int32_t *depth = wl_malloc((size_t)g->n * sizeof(int32_t));
    NodeID *q = wl_malloc((size_t)g->n * sizeof(NodeID));
    int64_t head = 0, tl = 0, u, k;

    for (u = 0; u < g->n; u++)
        depth[u] = -1;
    depth[src] = 0;
    q[tl++] = src;
    while (head < tl) {
        NodeID x = q[head++];

        for (k = g->index[x]; k < g->index[x + 1]; k++)
            if (depth[g->neigh[k]] < 0) {
                depth[g->neigh[k]] = depth[x] + 1;
                q[tl++] = g->neigh[k];
            }
    }
    for (u = 0; u < g->n; u++) {
        if ((depth[u] < 0) != (parent[u] < 0))
            wl_fail("bfs reachability");
        if (u != src && parent[u] >= 0 && depth[parent[u]] != depth[u] - 1)
            wl_fail("bfs parent depth");
    }
    free(q);
    free(depth);
}

static void verify_sssp(const Graph *g, NodeID src, const WeightT *dist)
{
    /* Bellman-Ford style relaxation to a fixed point: slow but simple. */
    WeightT *d = wl_malloc((size_t)g->n * sizeof(WeightT));
    int64_t u, k;
    int changed = 1;

    for (u = 0; u < g->n; u++)
        d[u] = kDistInf;
    d[src] = 0;
    while (changed) {
        changed = 0;
        for (u = 0; u < g->n; u++)
            if (d[u] != kDistInf)
                for (k = g->index[u]; k < g->index[u + 1]; k++)
                    if (d[u] + g->wneigh[k].w < d[g->wneigh[k].v]) {
                        d[g->wneigh[k].v] = d[u] + g->wneigh[k].w;
                        changed = 1;
                    }
    }
    for (u = 0; u < g->n; u++)
        if (d[u] != dist[u])
            wl_fail("sssp distance");
    free(d);
}
#endif

/* SourcePicker: random vertices with non-zero degree. */
static NodeID pick_source(const Graph *g, mt19937 *rng)
{
    NodeID s;

    do {
        s = (NodeID)(mt_next(rng) % (uint32_t)g->n);
    } while (out_degree(g, s) == 0);
    return s;
}

int main(void)
{
    Graph g;
    NodeID *parent[GAPBS_BFS_TRIALS], *frontier;
    WeightT *dist[GAPBS_SSSP_TRIALS];
    uint64_t *front, *curr;
    SQueue q;
    Bins bins = { 0, 0, 0 };
    Bin scratch = { 0, 0, 0 };
    mt19937 *rng = wl_malloc(sizeof(mt19937));
    NodeID bfs_src[GAPBS_BFS_TRIALS], sssp_src[GAPBS_SSSP_TRIALS];
    uint64_t ck = 0;
    int t;

    wl_start("gapbs");
    load_graph(&g);
    printf("scale %d degree %d: %ld vertices, %ld directed edges\n",
           GAPBS_SCALE, GAPBS_DEGREE, (long)g.n, (long)g.m);

    /* One result array per trial (GAPBS returns a fresh pvector per run);
     * results are hashed after the measured phases. */
    for (t = 0; t < GAPBS_BFS_TRIALS; t++)
        parent[t] = wl_malloc((size_t)g.n * sizeof(NodeID));
    for (t = 0; t < GAPBS_SSSP_TRIALS; t++)
        dist[t] = wl_malloc((size_t)g.n * sizeof(WeightT));
    q.shared = wl_malloc((size_t)g.n * sizeof(NodeID));
    front = wl_malloc(BM_WORDS(g.n) * sizeof(uint64_t));
    curr = wl_malloc(BM_WORDS(g.n) * sizeof(uint64_t));
    frontier = wl_malloc((size_t)g.m * sizeof(NodeID));

    mt_seed(rng, (uint32_t)kRandSeed);
    for (t = 0; t < GAPBS_BFS_TRIALS; t++)
        bfs_src[t] = pick_source(&g, rng);
    for (t = 0; t < GAPBS_SSSP_TRIALS; t++)
        sssp_src[t] = pick_source(&g, rng);

    /* Warm-up SSSP so the bins' first-touch growth (realloc) is not inside
     * the measured phase. */
    delta_step(&g, sssp_src[0], 1, dist[0], frontier, &bins, &scratch);

    {
        BENCH_BEGIN();
        for (t = 0; t < GAPBS_BFS_TRIALS; t++)
            dobfs(&g, bfs_src[t], parent[t], &q, front, curr);
        BENCH_END("bfs");
    }

    {
        BENCH_BEGIN();
        for (t = 0; t < GAPBS_SSSP_TRIALS; t++)
            delta_step(&g, sssp_src[t], 1, dist[t], frontier, &bins, &scratch);
        BENCH_END("sssp");
    }

#ifdef WL_HOST
    for (t = 0; t < GAPBS_BFS_TRIALS; t++)
        verify_bfs(&g, bfs_src[t], parent[t]);
    for (t = 0; t < GAPBS_SSSP_TRIALS; t++)
        verify_sssp(&g, sssp_src[t], dist[t]);
    printf("host verification passed\n");
#endif

    for (t = 0; t < GAPBS_BFS_TRIALS; t++)
        ck = wl_hash_bytes(ck, parent[t], (size_t)g.n * sizeof(NodeID));
    for (t = 0; t < GAPBS_SSSP_TRIALS; t++)
        ck = wl_hash_bytes(ck, dist[t], (size_t)g.n * sizeof(WeightT));
    wl_checksum(ck);
    return 0;
}

#endif /* GAPBS_GEN */
