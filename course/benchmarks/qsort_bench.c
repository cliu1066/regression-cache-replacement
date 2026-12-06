/* ECE 462/562 - riscv-tests qsort, measured with the lab's HPM harness.
 *
 * The kernel and data set are copied unchanged from
 * chipyard/toolchains/riscv-tools/riscv-tests/benchmarks/qsort
 * (qsort_main.c and dataset1.h -> qsort_dataset.h; BSD license, (c) 2012-2015 The Regents of the
 * University of California). Only the harness differs: BENCH_BEGIN/BENCH_END
 * from metrics.h replace setStats(), so the run prints the same per-phase table
 * as isp_bench, including dc_miss.
 *
 * Phases, in the same order as the riscv-tests binary (built there with
 * -DPREALLOCATE=1):
 *   warmup  sort the already sorted reference array and read the input once,
 *           so the measured sort starts with its data in the cache (the
 *           riscv-tests PREALLOCATE step, measured here too)
 *   qsort   Numerical Recipes quicksort of 2048 ints, insertion sort below
 *           10 elements
 *
 * Every config must print the same CHECKSUM line and VERIFY,ok.
 *
 * Note: this binary links against htif_nano like isp_bench, not the
 * riscv-tests crt, so arrays sit at different addresses and the per-set
 * mapping (and so the exact miss counts) can differ from qsort.riscv.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "metrics.h"

volatile uint64_t sink;

#define INSERTION_THRESHOLD 10
#define NSTACK 50

#define type int
#include "qsort_dataset.h"

#define SWAP(a,b) do { typeof(a) temp=(a);(a)=(b);(b)=temp; } while (0)
#define SWAP_IF_GREATER(a, b) do { if ((a) > (b)) SWAP(a, b); } while (0)

static void insertion_sort(size_t n, type arr[])
{
  type *i, *j;
  type value;
  for (i = arr+1; i < arr+n; i++)
  {
    value = *i;
    j = i;
    while (value < *(j-1))
    {
      *j = *(j-1);
      if (--j == arr)
        break;
    }
    *j = value;
  }
}

__attribute__((noinline))
void sort(size_t n, type arr[])
{
  type* ir = arr+n;
  type* l = arr+1;
  type* stack[NSTACK];
  type** stackp = stack;

  for (;;)
  {
    if ( ir-l < INSERTION_THRESHOLD )
    {
      insertion_sort(ir - l + 1, l - 1);

      if ( stackp == stack ) break;

      ir = *stackp--;
      l = *stackp--;
    }
    else
    {
      SWAP(arr[((l-arr) + (ir-arr))/2-1], l[0]);
      SWAP_IF_GREATER(l[-1], ir[-1]);
      SWAP_IF_GREATER(l[0], ir[-1]);
      SWAP_IF_GREATER(l[-1], l[0]);

      type* i = l+1;
      type* j = ir;

      type a = l[0];

      for (;;) {
        while (*i++ < a);
        while (*(j-- - 2) > a);
        if (j < i) break;
        SWAP(i[-1], j[-1]);
      }

      l[0] = j[-1];
      j[-1] = a;
      stackp += 2;

      if ( ir-i+1 >= j-l )
      {
        stackp[0] = ir;
        stackp[-1] = i;
        ir = j-1;
      }
      else
      {
        stackp[0] = j-1;
        stackp[-1] = l;
        l = i;
      }
    }
  }
}

/* Reads every input element (the riscv-tests PREALLOCATE step does this with
 * verify(input_data, input_data)). */
static uint64_t touch_input(void)
{
  uint64_t s = 0;
  for (int i = 0; i < DATA_SIZE; i++)
    s += ((volatile type*)input_data)[i];
  return s;
}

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
  printf("qsort_bench\n");
  hpm_setup();

  {
    BENCH_BEGIN();
    sort(DATA_SIZE, verify_data);
    sink = touch_input();
    BENCH_END("warmup");
  }
  {
    BENCH_BEGIN();
    sort(DATA_SIZE, input_data);
    BENCH_END("qsort");
  }

  int bad = check(DATA_SIZE, input_data, verify_data);
  printf("CHECKSUM,%lu\n", (unsigned long)checksum(DATA_SIZE, input_data));
  if (bad) {
    printf("VERIFY,FAIL at %d\n", bad - 1);
    return 1;
  }
  printf("VERIFY,ok\n");
  return 0;
}
