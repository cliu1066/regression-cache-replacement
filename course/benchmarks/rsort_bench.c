/* ECE 462/562 - riscv-tests rsort, measured with the lab's HPM harness.
 *
 * The sort kernel and data set are copied unchanged from
 * chipyard/toolchains/riscv-tools/riscv-tests/benchmarks/rsort (rsort.c and
 * dataset1.h -> rsort_dataset.h; BSD license, (c) 2012-2015 The Regents of the
 * University of California). Only the harness differs: BENCH_BEGIN/BENCH_END
 * from metrics.h replace setStats(), so the run prints the same per-phase table
 * as isp_bench, including dc_miss.
 *
 * Phases, in the same order as the riscv-tests binary (built there with
 * -DPREALLOCATE=1):
 *   warmup  sort the already sorted reference array and read the input once,
 *           so the measured sort starts with its data in the cache (this is
 *           the riscv-tests PREALLOCATE step, measured here too)
 *   rsort   radix sort of the 2048 inputs: 4 passes of 8 bits, each one
 *           counting into 256 buckets and scattering into a scratch array
 *
 * Every config must print the same CHECKSUM line and VERIFY,ok.
 *
 * Note: this binary links against htif_nano like isp_bench, not the
 * riscv-tests crt, so arrays sit at different addresses and the per-set
 * mapping (and so the exact miss counts) can differ from rsort.riscv.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <limits.h>

#include "metrics.h"

volatile uint64_t sink;

#define type unsigned int
#include "rsort_dataset.h"

#define LOG_BASE 8
#define BASE (1 << LOG_BASE)

#define fetch_add(ptr, inc) ((*(ptr) += (inc)) - (inc))
/* The counting loop ignores fetch_add's return value, as in the original. */
#pragma GCC diagnostic ignored "-Wunused-value"

/* riscv-tests builds with -fno-tree-loop-distribute-patterns; keep gcc from
 * turning the bucket-clearing loop into a memset call here as well. */
__attribute__((noinline, optimize("no-tree-loop-distribute-patterns")))
void sort(size_t n, type* arrIn, type* scratchIn)
{
  size_t log_exp = 0;
  size_t buckets[BASE];
  size_t *bucket = buckets;
  asm("":"+r"(bucket));
  type *arr = arrIn, *scratch = scratchIn, *p;
  size_t *b;

  while (log_exp < CHAR_BIT * sizeof(type))
  {
    for (b = bucket; b < bucket + BASE; b++)
      *b = 0;

    for (p = arr; p < &arr[n-3]; p += 4)
    {
      type a0 = p[0];
      type a1 = p[1];
      type a2 = p[2];
      type a3 = p[3];
      fetch_add(&bucket[(a0 >> log_exp) % BASE], 1);
      fetch_add(&bucket[(a1 >> log_exp) % BASE], 1);
      fetch_add(&bucket[(a2 >> log_exp) % BASE], 1);
      fetch_add(&bucket[(a3 >> log_exp) % BASE], 1);
    }
    for ( ; p < &arr[n]; p++)
      bucket[(*p >> log_exp) % BASE]++;

    size_t prev = bucket[0];
    prev += fetch_add(&bucket[1], prev);
    for (b = &bucket[2]; b < bucket + BASE; b += 2)
    {
      prev += fetch_add(&b[0], prev);
      prev += fetch_add(&b[1], prev);
    }
    _Static_assert(BASE % 2 == 0, "BASE must be even");

    for (p = &arr[n-1]; p >= &arr[3]; p -= 4)
    {
      type a0 = p[-0];
      type a1 = p[-1];
      type a2 = p[-2];
      type a3 = p[-3];
      size_t* pb0 = &bucket[(a0 >> log_exp) % BASE];
      size_t* pb1 = &bucket[(a1 >> log_exp) % BASE];
      size_t* pb2 = &bucket[(a2 >> log_exp) % BASE];
      size_t* pb3 = &bucket[(a3 >> log_exp) % BASE];
      type* s0 = scratch + fetch_add(pb0, -1);
      type* s1 = scratch + fetch_add(pb1, -1);
      type* s2 = scratch + fetch_add(pb2, -1);
      type* s3 = scratch + fetch_add(pb3, -1);
      s0[-1] = a0;
      s1[-1] = a1;
      s2[-1] = a2;
      s3[-1] = a3;
    }
    for ( ; p >= &arr[0]; p--)
      scratch[--bucket[(*p >> log_exp) % BASE]] = *p;

    type* tmp = arr;
    arr = scratch;
    scratch = tmp;

    log_exp += LOG_BASE;
  }
  if (arr != arrIn)
    memcpy(arr, scratch, n*sizeof(type));
}

static type scratch[DATA_SIZE];

/* Reads every input element (the riscv-tests PREALLOCATE step does this with
 * verify(input_data, input_data)). */
static uint64_t touch_input(void)
{
  uint64_t s = 0;
  for (int i = 0; i < DATA_SIZE; i++)
    s += ((volatile type*)input_data)[i];
  return s;
}

/* 0 if input_data now equals verify_data, else 1 + first mismatching index. */
static int check(void)
{
  for (int i = 0; i < DATA_SIZE; i++)
    if (input_data[i] != verify_data[i])
      return i + 1;
  return 0;
}

/* FNV-1a over the sorted array: identical on every config. */
static uint64_t checksum(void)
{
  uint64_t h = 1469598103934665603ULL;
  for (int i = 0; i < DATA_SIZE; i++) {
    h ^= input_data[i];
    h *= 1099511628211ULL;
  }
  return h;
}

int main(void)
{
  printf("rsort_bench\n");
  hpm_setup();

  {
    BENCH_BEGIN();
    sort(DATA_SIZE, verify_data, scratch);
    sink = touch_input();
    BENCH_END("warmup");
  }
  {
    BENCH_BEGIN();
    sort(DATA_SIZE, input_data, scratch);
    BENCH_END("rsort");
  }

  int bad = check();
  printf("CHECKSUM,%lu\n", (unsigned long)checksum());
  if (bad) {
    printf("VERIFY,FAIL at %d\n", bad - 1);
    return 1;
  }
  printf("VERIFY,ok\n");
  return 0;
}
