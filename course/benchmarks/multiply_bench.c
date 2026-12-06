/* ECE 462/562 - riscv-tests multiply, measured with the lab's HPM harness.
 *
 * The kernel and data set are copied unchanged from
 * chipyard/toolchains/riscv-tools/riscv-tests/benchmarks/multiply
 * (multiply.c and dataset1.h -> multiply_dataset.h; BSD license, (c) 2012-2015 The Regents of the
 * University of California). Only the harness differs: BENCH_BEGIN/BENCH_END
 * from metrics.h replace setStats(), so the run prints the same per-phase table
 * as isp_bench, including dc_miss.
 *
 * Phases, in the same order as the riscv-tests binary (built there with
 * -DPREALLOCATE=1):
 *   warmup    one pass over the inputs (the riscv-tests PREALLOCATE step,
 *             measured here too)
 *   multiply  shift-and-add software multiply of 100 int pairs
 *
 * Every config must print the same CHECKSUM line and VERIFY,ok.
 *
 * Note: this binary links against htif_nano like isp_bench, not the
 * riscv-tests crt, so arrays sit at different addresses and the per-set
 * mapping (and so the exact miss counts) can differ from multiply.riscv.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "metrics.h"

volatile uint64_t sink;

#include "multiply_dataset.h"

__attribute__((noinline))
int multiply( int x, int y )
{

 int i;
 int result = 0;

 for (i = 0; i < 32; i++) {
   if ((x & 0x1) == 1)
     result = result + y;

   x = x >> 1;
   y = y << 1;
 }

 return result;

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
  printf("multiply_bench\n");
  hpm_setup();

  {
    BENCH_BEGIN();
    for (int i = 0; i < DATA_SIZE; i++)
      results_data[i] = multiply( input_data1[i], input_data2[i] );
    BENCH_END("warmup");
  }
  {
    BENCH_BEGIN();
    for (int i = 0; i < DATA_SIZE; i++)
      results_data[i] = multiply( input_data1[i], input_data2[i] );
    BENCH_END("multiply");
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
