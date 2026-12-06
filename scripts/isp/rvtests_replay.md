# riscv-tests benchmarks: replayed D$ misses (32 x 8, measured region only)

Traces: `spike --log-commits` on the stock Chipyard riscv-tests binaries
(`$RISCV/riscv64-unknown-elf/share/riscv-tests/benchmarks/<t>.riscv`), converted with
`spike_to_csv.py --phases roi` (mm: 8 windows `w1..w8`, dhrystone: 2 windows `w1,w2`), replayed with
`replay_isp.py`. Per-test tables: `data/rvtests/<t>.md`. Misses are counted inside the measured
windows (between the paired `mcycle` reads), which is what the benchmark's cycle count covers.

| policy | vvadd | memcpy | mm | multiply | spmv | qsort | rsort | median | towers | dhrystone |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| lru | 1 | 503 | 7 | 1 | 547 | 1 | 491 | 1 | 1 | 1 |
| belady | 1 | 502 | 7 | 1 | 357 | 1 | 226 | 1 | 1 | 1 |
| random | 1 | 503 | 7 | 1 | 670 | 5 | 918 | 1 | 1 | 1 |
| ranklin-fp32 | 1 | 502 | 7 | 1 | 530 | 42 | 1643 | 1 | 1 | 1 |
| linregmixed-int8 | 1 | 502 | 7 | 1 | 540 | 48 | 1813 | 1 | 1 | 1 |
| dpc3branch-int8 | 1 | 502 | 7 | 1 | 576 | 47 | 1903 | 1 | 1 | 1 |
| dpc3branch-fp32 | 1 | 502 | 7 | 1 | 572 | 47 | 1896 | 1 | 1 | 1 |
| dpc3irreg-int8 | 1 | 502 | 7 | 1 | 608 | 37 | 2137 | 1 | 1 | 1 |
| dpc3stream-int8 | 1 | 503 | 7 | 1 | 536 | 27 | 4191 | 1 | 1 | 1 |
| l1dstream-int8 | 1 | 502 | 7 | 1 | 547 | 1 | 573 | 1 | 1 | 1 |
| l1dirreg-int8 | 1 | 503 | 7 | 1 | 547 | 1 | 642 | 1 | 1 | 1 |
| l1dbranch-int8 | 1 | 502 | 7 | 1 | 547 | 1 | 644 | 1 | 1 | 1 |
| polymixed-int8 | 1 | 503 | 7 | 1 | 563 | 1 | 2791 | 1 | 1 | 1 |
| rankpoly-int8 | 1 | 503 | 7 | 1 | 598 | 1 | 2772 | 1 | 1 | 1 |
| sampler LRU vs dpc3branch-int8 (n=1, 3-bit PSEL) | 1 | 503 | 7 | 1 | 547 | 1 | 491 | 1 | 1 | 1 |
| sampler LRU vs dpc3branch-int8 (n=2, 3-bit PSEL) | 1 | 503 | 7 | 1 | 556 | 1 | 491 | 1 | 1 | 1 |

- riscv-tests warm the cache before the measured region (each data line used in the region was
  already touched before it, except in memcpy), and most data sets fit in 16 KiB. So vvadd, mm, multiply,
  median, towers, dhrystone have almost no misses to save.
- memcpy: all 502 misses are first touches of the destination; Belady cannot do better.
- spmv (Belady -35%) and rsort (Belady -54%) are the only tests where replacement matters.
  The static MRU-style models lose badly on rsort (+235% to +750%) and on qsort (1 -> 27-48 misses);
  the L1D models stay close to LRU. The sampler stays on LRU (policy B used for 0-1% of accesses)
  and matches LRU everywhere.

## rsort_bench (rsort with the HPM harness)

`course/benchmarks/rsort_bench.c` is the riscv-tests rsort kernel and data set, unchanged, timed with
`BENCH_BEGIN`/`BENCH_END` like isp_bench, so hardware runs print `dc_miss`. Phases: `warmup` (the
riscv-tests PREALLOCATE step: sort the sorted reference array, read the input) and `rsort` (the timed sort;
171,142 instructions vs 171,154 in rsort.riscv). It links against htif_nano, so addresses differ slightly
from rsort.riscv. Replay (`data/rvtests/rsort_bench.md`):

| policy | warmup | rsort | total | vs LRU |
|---|---:|---:|---:|---:|
| lru | 723 | 481 | 1,204 | |
| belady | 478 | 236 | 714 | -40.7% |
| dpc3branch-int8 | 1,259 | 1,836 | 3,095 | +157.1% |
| dpc3branch-fp32 | 1,221 | 1,793 | 3,014 | +150.3% |
| linregmixed-int8 | 1,285 | 1,757 | 3,042 | +152.7% |
| ranklin-fp32 | 1,210 | 1,662 | 2,872 | +138.5% |
| l1dbranch-int8 | 847 | 702 | 1,549 | +28.7% |
| duel N1 (LRU vs dpc3branch-int8) | 723 | 481 | 1,204 | 0.0% |
| duel N2 | 732 | 481 | 1,213 | +0.7% |
