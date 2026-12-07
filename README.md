# Learned Cache Replacement (ECE 562)

A regression-based replacement policy for the Rocket core's L1 data cache (Chipyard), compared against LRU and Random.
Every config uses a 16 KiB, 8-way D$ (32 sets x 64 B lines).

## Where things are

| Path | What |
|---|---|
| `student-work/patches/reg-replacement/` | The policy: `RegReplacement.scala` (hardware), `RegWeights.scala` (models), `RegConfigs.scala` (configs), `RegDuel.scala` (set dueling), `apply.sh` (install and run) |
| `student-work/patches/dcache-exact-fill/` | DCache patch that tells the policy when a line is inserted (applied by `apply.sh`) |
| `course/benchmarks/` | `isp_bench` and the riscv-tests ports (`rsort_bench`, `qsort_bench`, `memcpy_bench`, `multiply_bench`, `vvadd_bench`), all printing per-phase cycles and `dc_miss` |
| `student-work/benchmarks/` | Workload suite (astar, bzip2, dijkstra, gapbs, health, lua, mst, stencil), see its README |
| `student-work/results/` | Hardware results, one folder per run: `reg-<group>-<id>/` |
| `scripts/dpc3/` | Model training from DPC-3 SPEC traces (ChampSim) and the L1 D$ replay engine |
| `scripts/isp/` | Replay of RISC-V benchmarks from spike traces, reuse-distance figure, set-dueling replay |
| `docs/` | Course docs; `docs/figures/` has the reuse-distance figure |

## How to run

All commands run inside the course container. `/workspace/chipyard` resets when the container exits, but `apply.sh` reinstalls everything on every run.

1. Start the container (on the host):
   ```bash
   docker compose run --rm chipyard
   ```

2. Run a group of configs on a benchmark:
   ```bash
   bash /workspace/student-work/patches/reg-replacement/apply.sh --run-compare /workspace/output/rsort_bench.riscv
   ```
   This installs the patches, builds the benchmarks, builds each config's simulator once, runs it, and prints where the results were saved. If you leave out the program it runs `isp_bench`.

### Run groups

| Option | Configs |
|---|---|
| `--run-compare` | LRU, Random, best L1D model, best DPC-3 model, both set duels |
| `--run-baseline` | LRU, Random |
| `--run-linreg` | linregmixed, linregmcf (int8, fp32) |
| `--run-poly` | polymixed, polymcf (int8, fp32) |
| `--run-ranking` | ranklin, rankpoly (int8, fp32) |
| `--run-dpc3` | dpc3stream, dpc3irreg, dpc3branch (int8, fp32) |
| `--run-l1d` | l1dstream, l1dirreg, l1dbranch (int8, fp32) |
| `--run-l1d-int8` | the three L1D models, int8 only |
| `--run-duel` | LRU, dpc3branch-int8, set duel with 1 and 2 shadow sets |
| `--run-all` | every config, including the exact-fill LRU check |

### Programs
- **Course benchmarks:** `/workspace/output/<name>.riscv`, for example `isp_bench`, `rsort_bench`, `qsort_bench`, `memcpy_bench`, `multiply_bench`, `vvadd_bench`.
- **Several programs at once:** list several paths after the option.
- **Workload suite:** add `--workloads` to run `isp_bench` plus all eight workloads.
- **Options:**
  - `JOBS=N` sets parallel build jobs.
  - `PARALLEL=N` runs N simulations at once.
  - `SIM_TIMEOUT=4h` stops a simulation after that long.

### Results
- **Where they go:** each run writes `student-work/results/reg-<group>-<id>/`.
  - With one program, there is one `<Config>.log` per config, plus `runs.csv`.
  - With several programs, there is one subfolder per program.
- **Reading a log:** each one has a per-phase table. Compare the `cycles` and `dc_miss` columns, and check that the run printed `VERIFY,ok` or the same `CHECKSUM`.
- **Summary table** for multi-program runs:
  ```bash
  python3 /workspace/student-work/benchmarks/scripts/parse_results.py <results dir>
  ```
- **File permissions:** the container creates result folders as root. Run this so git on the host can read them:
  ```bash
  chmod -R a+rX /workspace/student-work/results
  ```

### Run one config by hand
```bash
bash /workspace/student-work/patches/reg-replacement/apply.sh
cd /workspace/chipyard && source env.sh
make -C /workspace/course/benchmarks
cd /workspace/chipyard/sims/verilator
make CONFIG=Dpc3BranchInt8Config
./simulator-chipyard.harness-Dpc3BranchInt8Config /workspace/output/isp_bench.riscv
```
- `make find-configs` lists every config.
- `Lru8WayConfig` and `ExactLru8WayConfig` must give identical results; if they don't, the DCache patch is broken.

## Adding a model
1. Add a `RegModel` to `RegWeights.scala` and list it in `models`. Weights apply to the raw counter values.
2. Add a config to `RegConfigs.scala`.
3. Rerun `apply.sh`.

## Replay (no hardware build)
The replay engine predicts D$ misses for every model in seconds, usually within a few percent of hardware. Run spike in the container:
```bash
spike --log-commits /workspace/output/isp_bench.riscv 2> /workspace/student-work/traces/isp_bench.commits
```
Then on the host (needs `data/.venv`):
```bash
data/.venv/bin/python scripts/isp/spike_to_csv.py student-work/traces/isp_bench.commits student-work/traces/isp_bench.csv
```
```bash
data/.venv/bin/python scripts/isp/replay_isp.py student-work/traces/isp_bench.csv --hw-logs student-work/results
```

Training the models from DPC-3 traces: start from `scripts/dpc3/build_champsim.sh`, then `pipeline.sh`, `train_linear.py` (LLC models), and `run_l1d.sh` with `train_l1d.py` (L1D models).

## Troubleshooting
- **Config not found:** rerun `apply.sh`, then `make find-configs`.
- **Edits not picked up:** `rm -f /workspace/chipyard/.classpath_cache/chipyard.jar` and rebuild.
- **`unknown Replacement Policy type`:** the policy string must be a model in `RegWeights.scala` plus `-int8` or `-fp32`, and `apply.sh` must have been rerun.
- **Git can't read new results:** run the `chmod` command from Results above.
