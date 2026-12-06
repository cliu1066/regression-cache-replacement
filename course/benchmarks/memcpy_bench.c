/* ECE 462/562 - riscv-tests memcpy, measured with the lab's HPM harness.
 *
 * The kernel and data set are copied unchanged from
 * chipyard/toolchains/riscv-tools/riscv-tests/benchmarks/memcpy
 * (memcpy_main.c, common/syscalls.c memcpy and dataset1.h -> memcpy_dataset.h; BSD license, (c) 2012-2015 The Regents of the
 * University of California). Only the harness differs: BENCH_BEGIN/BENCH_END
 * from metrics.h replace setStats(), so the run prints the same per-phase table
 * as isp_bench, including dc_miss.
 *
 * Phases, in the same order as the riscv-tests binary (built there with
 * -DPREALLOCATE=1):
 *   warmup  one copy, so the measured one starts with its data in the cache
 *           (the riscv-tests PREALLOCATE step, measured here too)
 *   memcpy  copy 4000 ints (16 KB in, 16 KB out: twice the 16 KB D$)
 *
 * riscv-tests links its own memcpy (common/syscalls.c, 8 words per
 * iteration); it is copied here as rt_memcpy so newlib's memcpy is not used.
 *
 * Every config must print the same CHECKSUM line and VERIFY,ok.
 *
 * Note: this binary links against htif_nano like isp_bench, not the
 * riscv-tests crt, so arrays sit at different addresses and the per-set
 * mapping (and so the exact miss counts) can differ from memcpy.riscv.
 */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "metrics.h"

volatile uint64_t sink;

#include "memcpy_dataset.h"

__attribute__((noinline))
void* rt_memcpy(void* dest, const void* src, size_t len)
{
  if ((((uintptr_t)dest | (uintptr_t)src | len) & (sizeof(uintptr_t)-1)) == 0) {
    const uintptr_t* s = src;
    uintptr_t *d = dest;
    uintptr_t *end = dest + len;
    while (d + 8 < end) {
      uintptr_t reg[8] = {s[0], s[1], s[2], s[3], s[4], s[5], s[6], s[7]};
      d[0] = reg[0];
      d[1] = reg[1];
      d[2] = reg[2];
      d[3] = reg[3];
      d[4] = reg[4];
      d[5] = reg[5];
      d[6] = reg[6];
      d[7] = reg[7];
      d += 8;
      s += 8;
    }
    while (d < end)
      *d++ = *s++;
  } else {
    const char* s = src;
    char *d = dest;
    while (d < (char*)(dest + len))
      *d++ = *s++;
  }
  return dest;
}

static int results_data[DATA_SIZE] __attribute__((aligned(64)));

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
  printf("memcpy_bench\n");
  hpm_setup();

  {
    BENCH_BEGIN();
    rt_memcpy(results_data, input_data, sizeof(int) * DATA_SIZE);
    BENCH_END("warmup");
  }
  {
    BENCH_BEGIN();
    rt_memcpy(results_data, input_data, sizeof(int) * DATA_SIZE);
    BENCH_END("memcpy");
  }

  int bad = check(DATA_SIZE, results_data, input_data);
  printf("CHECKSUM,%lu\n", (unsigned long)checksum(DATA_SIZE, results_data));
  if (bad) {
    printf("VERIFY,FAIL at %d\n", bad - 1);
    return 1;
  }
  printf("VERIFY,ok\n");
  return 0;
}
