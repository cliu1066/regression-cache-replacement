/* Olden "health" workload (stand-in for SPEC 471.omnetpp).
 *
 * A time-stepped simulation of a hierarchical health-care system: a 4-ary
 * tree of villages, each with a hospital whose patients live on malloc'd
 * doubly-linked lists that are walked, appended to (always at the tail) and
 * unlinked every step. Like omnetpp it is dominated by small heap objects and
 * pointer chasing rather than array streaming.
 *
 * Olden sources from third_party/olden/health with one patch,
 * olden-health-nofpu.patch, applied by the Makefile: the core has no FPU and
 * the toolchain has no soft-float libraries, so my_rand() returns its
 * integer state in [0, IM) instead of a float in [0, 1), the probability
 * thresholds are scaled by IM, and the result totals are integers. The
 * random sequence, and so the simulation, follows the same recurrence; only
 * float rounding of the reseed step is gone.
 *
 * This file replaces main() so that tree construction is outside the
 * measured phase.
 *
 * Sizing: HEALTH_LEVELS (tree depth) and HEALTH_STEPS (time steps).
 * Villages = (4^levels - 1) / 3, about 200 B each before patients arrive.
 */
#include "bench.h"
#include "health.h"

/* The patched upstream health.c, with its main() renamed. */
#define main olden_health_main
#include "health.c"
#undef main

#ifndef HEALTH_LEVELS
#define HEALTH_LEVELS 5
#endif
#ifndef HEALTH_STEPS
#define HEALTH_STEPS 40
#endif
#ifndef HEALTH_SEED
#define HEALTH_SEED 1
#endif

int main(void)
{
    struct Village *top;
    struct Results r;
    long t;
    uint64_t ck;

    wl_start("health");
    max_level = HEALTH_LEVELS;
    max_time = HEALTH_STEPS;
    seed = HEALTH_SEED;
    printf("levels %d steps %ld\n", max_level, max_time);

    top = alloc_tree(max_level, 0, NULL);

    {
        BENCH_BEGIN();
        for (t = 0; t < max_time; t++)
            sim(top);
        BENCH_END("sim");
    }

    {
        BENCH_BEGIN();
        r = get_results(top);
        BENCH_END("results");
    }

    printf("patients %ld, time %ld, hospitals %ld\n", (long)r.total_patients,
           (long)r.total_time, (long)r.total_hosps);
    ck = wl_hash(0, (uint64_t)r.total_patients);
    ck = wl_hash(ck, (uint64_t)r.total_time);
    ck = wl_hash(ck, (uint64_t)r.total_hosps);
    wl_checksum(ck);
    return 0;
}
