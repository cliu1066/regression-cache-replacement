# Workload suite for the replacement-policy evaluation

`isp_bench` alone gives the L1 D$ replacement policy little to work with:
most of its misses come from one stage (`bgmodel`) that misses under any
policy. This suite adds eight bare-metal workloads, one or two per SPEC CPU
category the regression models were trained on, sized for RTL simulation of
`LinReg8WayBaseConfig` (16 KiB, 8-way, 32 sets, blocking D$, no L2, no FPU).

| Workload | Stands in for | Source | Measured phases | What the D$ sees |
|---|---|---|---|---|
| `gapbs` | mcf | C port of GAPBS kernels (Kronecker graph, scale 12, degree 8) | `bfs` (4 sources), `sssp` (2 sources) | CSR graph of ~660 KiB (53K directed edges): irregular neighbour reads, 16 KiB per-vertex arrays, bitmaps |
| `mst` | mcf | Olden `mst` (256 vertices) | `mst` | per-vertex chained hash tables, ~1.6 MiB of small heap nodes, pointer chasing |
| `dijkstra` | astar / mcf | MiBench `network/dijkstra` (3 of the 100 "large" queries) | `dijkstra` | 40 KiB adjacency matrix rows + a malloc'd linked-list queue walked to its tail |
| `astar` | astar | justinhj/astar-algorithm-cpp (64x64 grid, 4 searches) | `astar` | binary-heap open list, hashed node map, fixed node pool |
| `bzip2` | bzip2 | libbzip2 1.0.8 (16 KiB of C source text, level 1) | `compress`, `decompress` | 256 KiB `ftab` + block/suffix arrays (BWT sort); inverse-BWT walk of `tt[]` |
| `lua` | gcc | Lua 5.4.7 running `lua/minicc.lua`, a small optimising compiler | `parse`, `opt`, `codegen`, `exec` | interpreter + GC heap of tables and strings, AST/IR data structures |
| `health` | omnetpp | Olden `health` (5 levels, 40 steps) | `sim`, `results` | 341 villages, patients on malloc'd doubly-linked lists, appended at the tail |
| `stencil` | lbm (control) | PolyBench 4.2.1 `jacobi-2d`, `heat-3d`, `fdtd-2d` | `jacobi2d`, `heat3d`, `fdtd2d` | regular sweeps over 48-108 KiB grids: little reuse for a policy to exploit |

`stencil` is a deliberate control. Streaming stencils should come out about
the same under LRU, Random and the learned policies. What it checks is that a
learned policy does not do *worse* on scan-like traffic.

Every workload, like `isp_bench`, prints the course per-phase counter table
(`course/benchmarks/metrics.h`), then `total cycles … instret …` (the whole
program, setup included) and `CHECKSUM,<n>`. Setup (input generation, graph
and tree construction, copying) is never inside a measured phase.

## Usage (inside the course container)

```bash
cd /workspace/chipyard && source env.sh
make -C /workspace/student-work/benchmarks          # -> /workspace/output/workloads/*.riscv
make -C /workspace/student-work/benchmarks check    # spike without an FPU vs host builds
```

`make check` builds every workload natively as well (`/workspace/output/workloads/host/`).
It runs each RISC-V binary on spike with `--isa=rv64imac` (no F/D), so any
floating-point instruction that executes traps and fails the run. Each spike
checksum must equal the host build's. The reference checksums go to
`/workspace/output/workloads/expected.csv`.

To run the policies, use the extended `apply.sh`. It builds each config's
simulator once and runs every program on it:

```bash
P=/workspace/student-work/patches/linreg-replacement/apply.sh
PARALLEL=9 bash $P --run-calibration --workloads      # LRU + Random only
PARALLEL=9 bash $P --run-standardization --workloads  # + linreg5raw int8/fp32
PARALLEL=9 bash $P --run-all --workloads              # all 11 configs
python3 /workspace/student-work/benchmarks/scripts/parse_results.py <results dir>
```

`--workloads` means `isp_bench` plus the eight binaries here. You can also
list `.riscv` files explicitly. With more than one program, results go to
`<results dir>/<benchmark>/<config>.log`. `parse_results.py` writes
`phases.csv` and `summary.csv`, prints cycles and D$ misses relative to
`Lru8WayConfig`, and flags any run whose checksum differs between configs or
from the host reference. `apply.sh` builds every simulator first, then runs
all (config, program) pairs from one pool: `PARALLEL=N` keeps N simulations
running at once (each uses one core and a few hundred MB).
`SIM_TIMEOUT=6h` bounds each run.

## Sizing

The simulator runs at roughly 5,000 instructions per second, so `isp_bench`
(1.5M instructions) takes about 5 minutes. Defaults keep every workload at
4.5-14M instructions in total, about 15-45 minutes per run:

| Workload | Measured-phase instructions | Whole-program instructions |
|---|---:|---:|
| bzip2 | 13.3M | 13.6M |
| lua | 8.5M | 13.7M |
| mst | 1.6M | 10.1M |
| astar | 9.5M | 9.6M |
| stencil | 7.7M | 9.3M |
| dijkstra | 7.7M | 8.1M |
| gapbs | 4.1M | 6.5M |
| health | 4.4M | 4.6M |

(spike instruction counts; cycles on the core are roughly 2-4x these.)

Every size is a make variable, listed under "Sizing" in the `Makefile` (for
example `make GAPBS_SCALE=13 MST_VERTICES=384`). Changing one rebuilds only
that workload, and the binary prints the sizes it was built with. For
calibration, run `--run-calibration` first. If a workload's D$ misses barely
differ between LRU and Random, no policy can help on it at that size. Make it
larger, or treat it as a control.

Calibration at the default sizes (`results/linreg-calibration-NcOTaw`; whole
program, Random relative to LRU):

| Workload | LRU cycles | LRU D$ misses | Random cycles | Random D$ misses |
|---|---:|---:|---:|---:|
| astar | 18.24M | 148,926 | +4.5% | +22.7% |
| bzip2 | 23.41M | 211,833 | +1.2% | +5.5% |
| dijkstra | 27.98M | 15,414 | +0.3% | +31.5% |
| gapbs | 8.07M | 111,675 | +2.4% | +10.3% |
| health | 14.80M | 147,989 | +2.3% | +10.2% |
| isp_bench | 1.56M | 4,231 | -0.2% | -6.5% |
| lua | 15.05M | 33,864 | +2.0% | +44.1% |
| mst | 7.58M | 196,259 | +0.2% | -0.1% |
| stencil | 10.26M | 57,130 | +1.2% | +12.5% |

Every workload except `mst` separates the two baselines. `mst` misses the
same under both: its hash-chain walks over ~1.6 MiB are capacity misses with
no reuse inside 16 KiB. Shrinking it would not change that (even 64 vertices
is ~8x the cache), so it is kept as a second control alongside `stencil`.
Each run took 30-60 minutes, except `isp_bench` (6 min) and `mst` (about
1 h 50 min, mostly its graph setup).

## Constraints and how they are handled

- **No FPU.** `BaselineConfig` has `fpu = None`, and the toolchain ships only
  the `rv64imafdc/lp64d` libraries, so soft-float is not available. Code is
  built like `isp_bench`, and no F/D instruction may execute. `make check`
  enforces this.
- **Heap and stack.** `htif.ld` reserves 128 KiB of heap and 32 KiB of stack.
  The Makefile raises them to 32 MiB and 256 KiB with `--defsym`. The
  linker script's `PROVIDE`s give way to these, and the change affects only
  these binaries.
- **No file I/O.** Inputs are embedded at build time (`WL_INCBIN` in
  `common/bench.h`, using the assembler's `.incbin`).
- **Program loading.** `apply.sh` now preloads each program into simulated
  DRAM (`+loadmem`) instead of writing it over the serial TSI link. This
  gives an identical measured table for `isp_bench` on LRU and saves about
  3 minutes per run. `LOADMEM=0` restores the old behaviour.

## Changes to upstream code

The upstream sources in `third_party/` are unmodified (`third_party/SOURCES.md`
pins the revisions). Each adaptation is applied from outside them:

| Workload | Change | Effect on behaviour |
|---|---|---|
| all | own `main()` (upstream `main` renamed by macro) so setup is outside the measured phase; output replaced by a checksum | none on the kernels |
| health | `olden-health-nofpu.patch`: `my_rand` returns its integer state in [0, IM) instead of a float in [0,1); thresholds scaled by IM; totals are integers; `pow(2,n)` → shift | same random recurrence; only the float rounding in the reseed step is gone |
| astar | `float` → `int` while the library is included; `std::unordered_set` (whose float load factor runs F instructions) → `astar/wl_hash_set.h` | same searches and paths (all costs are small integers); node free/reuse order in the pool differs |
| lua | `lua/lua_bare.h` (force-included): `__builtin_setjmp` instead of newlib's FP-saving `setjmp`; `-ffixed-fs0..11` on the target; integer printing via `%ld` (newlib-nano has no `%lld`); fixed string-hash seed; version check (a `double` compare) disabled | none on the script; the script is integer-only by design |
| stencil | `stencil/pb_int.h`: data type `uint32_t`, `SCALAR_VAL(x)` = `x*8` truncated | numbers are meaningless as physics, loop nests and access pattern unchanged |
| gapbs | C port, serial; ID permutation and source picking use plain Fisher-Yates / modulo draws; graph built on the host (`-DGAPBS_GEN`) and embedded | graph statistics as GAPBS, vertex numbering differs from a native GAPBS run |
| dijkstra | per-query path printing compiled out; matrix parsed from the embedded `input.dat` | none |
| bzip2 | `BZ_NO_STDIO`, in-memory buffer API | none |

## Layout

```
Makefile                 build, host reference, `make check`
common/bench.{h,c}       harness: course metrics, checksum, PRNG, WL_INCBIN
<workload>/bench_main.*  one driver per workload
health/olden-health-nofpu.patch
lua/minicc.lua           the Lua workload's compiler
scripts/parse_results.py results summary
third_party/             vendored upstream sources (SOURCES.md)
```
