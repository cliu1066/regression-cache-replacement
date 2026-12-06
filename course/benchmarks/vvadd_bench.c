/* ECE 462/562 - riscv-tests vvadd, measured with the lab's HPM harness.
 *
 * The kernel and data set are copied unchanged from
 * chipyard/toolchains/riscv-tools/riscv-tests/benchmarks/vvadd
 * (vvadd_main.c and dataset1.h -> vvadd_dataset.h; BSD license, (c) 2012-2015 The Regents of the
 * University of California). Only the harness differs: BENCH_BEGIN/BENCH_END
 * from metrics.h replace setStats(), so the run prints the same per-phase table
 * as isp_bench, including dc_miss.
 *
 * Phases, in the same order as the riscv-tests binary (built there with
 * -DPREALLOCATE=1):
 *   warmup  one vvadd, so the measured one starts with its data in the cache
 *           (the riscv-tests PREALLOCATE step, measured here too)
 *   vvadd   c[i] = a[i] + b[i] over 300 ints
 *
 * Every config must print the same CHECKSUM line and VERIFY,ok.
 *
 * Note: this binary links against htif_nano like isp_bench, not the
 * riscv-tests crt, so arrays sit at different addresses and the per-set
 * mapping (and so the exact miss counts) can differ from vvadd.riscv.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "metrics.h"

volatile uint64_t sink;

#include "vvadd_dataset.h"

__attribute__((noinline, optimize("no-tree-loop-distribute-patterns")))
void vvadd( int n, int a[], int b[], int c[] )
{
  int i;
  for ( i = 0; i < n; i++ )
    c[i] = a[i] + b[i];
}

static int results_data[DATA_SIZE];

/* 0 if test equals ref, else 1 + first mismatching index. */
static int check(int n, const volatile int* test, const int* ref)
{
  for (int i = 0; i < n; i++)
    if (test[i] != ref[i])
      return i + 1;
  return 0;
}

/* FNV-1a over the result: identical on every config. */
static uint64_t checksum(int n, const int* a)
{
  uint64_t h = 1469598103934665603ULL;
  for (int i = 0; i < n; i++) {
    h ^= (uint32_t)a[i];
    h *= 1099511628211ULL;
  }
  return h;
}

int main(void)
{
  printf("vvadd_bench\n");
  hpm_setup();

  {
    BENCH_BEGIN();
    vvadd( DATA_SIZE, input1_data, input2_data, results_data );
    BENCH_END("warmup");
  }
  {
    BENCH_BEGIN();
    vvadd( DATA_SIZE, input1_data, input2_data, results_data );
    BENCH_END("vvadd");
  }

  int bad = check(DATA_SIZE, results_data, verify_data);
  printf("CHECKSUM,%lu\n", (unsigned long)checksum(DATA_SIZE, results_data));
  if (bad) {
    printf("VERIFY,FAIL at %d\n", bad - 1);
    return 1;
  }
  printf("VERIFY,ok\n");
  return 0;
}
