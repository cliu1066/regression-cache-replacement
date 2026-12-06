/* Shared harness for the replacement-policy workload suite.
 *
 * On the RISC-V target this wraps the course harness (course/benchmarks/
 * metrics.h), so every workload prints the same per-phase table as isp_bench
 * and the existing log parsers keep working. Built natively on the host
 * (WL_HOST), the CSR reads compile away and only the phase names and the
 * CHECKSUM line are printed: run the host build once to get the reference
 * checksum each simulated run must reproduce.
 *
 * Rules every workload follows:
 *   - setup (input generation, graph building, copying) happens outside the
 *     measured phases;
 *   - each measured phase is wrapped in BENCH_BEGIN()/BENCH_END("name");
 *   - the program ends with wl_checksum(), printing "CHECKSUM,<n>", which must
 *     be identical for every hardware config and for the host build.
 */
#ifndef WL_BENCH_H
#define WL_BENCH_H

#include <stdint.h>
#include <stdio.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef WL_HOST
#include "metrics.h"
#else
#define BENCH_BEGIN() do { } while (0)
#define BENCH_END(name) printf("%-10s (host build: no counters)\n", (name))
static inline void hpm_setup(void) { }
extern volatile uint64_t sink;
#endif

/* Same rolling hash isp_bench uses: shifts and a subtract only, because the
 * baseline multiplier takes ~64 cycles per 64-bit multiply. */
static inline uint64_t wl_hash(uint64_t h, uint64_t v)
{
    return (h << 5) - h + v;
}

uint64_t wl_hash_bytes(uint64_t h, const void *p, size_t n);

/* Small deterministic PRNG (xorshift64*), identical on host and target. The
 * multiply is only used during setup, never inside a measured phase. */
typedef struct { uint64_t s; } wl_rng;
static inline void wl_rng_seed(wl_rng *r, uint64_t seed)
{
    r->s = seed ? seed : 0x9E3779B97F4A7C15ull;
}
static inline uint64_t wl_rng_next(wl_rng *r)
{
    uint64_t x = r->s;
    x ^= x >> 12;
    x ^= x << 25;
    x ^= x >> 27;
    r->s = x;
    return x * 0x2545F4914F6CDD1Dull;
}
/* Uniform in [0, n), n > 0. The modulo bias is irrelevant here. */
static inline uint32_t wl_rng_below(wl_rng *r, uint32_t n)
{
    return (uint32_t)(wl_rng_next(r) >> 32) % n;
}

/* Embed a file into .rodata at build time (no file I/O on the bare-metal
 * target). Defines sym[] and sym_end[]; a NUL byte follows the data, so text
 * files can be used as C strings. `path` must be a string literal, usually a
 * -D macro set by the Makefile. */
#define WL_INCBIN(sym, path)                                                  \
    __asm__(".section .rodata\n"                                              \
            ".balign 64\n"                                                    \
            ".global " #sym "\n" #sym ":\n"                                   \
            ".incbin \"" path "\"\n"                                          \
            ".global " #sym "_end\n" #sym "_end:\n"                           \
            ".byte 0\n"                                                       \
            ".previous\n");                                                   \
    extern const unsigned char sym[];                                         \
    extern const unsigned char sym##_end[]

/* Allocation that aborts the run (non-zero exit) instead of returning NULL. */
void *wl_malloc(size_t n);
void *wl_calloc(size_t n, size_t size);
void *wl_realloc(void *p, size_t n);

/* Print the workload banner and program the performance counters. */
void wl_start(const char *name);

/* Print "CHECKSUM,<ck>". */
void wl_checksum(uint64_t ck);

/* Print a failure message and exit non-zero (the simulator exits non-zero
 * too, so apply.sh marks the run as failed). */
void wl_fail(const char *msg);

#ifdef __cplusplus
}
#endif

#endif /* WL_BENCH_H */
