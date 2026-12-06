# Linear Regression Cache Replacement (ECE 562)

Implements a regression-based L1 D$ replacement policy on Rocket (Chipyard), compared against LRU and Random.
All results (LRU, Random, LinRegMixed, LinRegMcf, PolyMixed, PolyMcf) under `student-work/results`.

## What's new

| Item | Location | Purpose |
|---|---|---|
| Exact-fill patch | `patches/dcache-exact-fill/` | Makes the D$ report true line insertions to the policy |
| Reg policy | `patches/reg-replacement/` | The regression-based replacement policy and its configs |
| `.gitignore` | repo root | Ignores `.metals/`, `.scala-build/`, `.bloop/`, `.bsp/`, `.vscode/` |

## Configurations

All configs, including the LRU and Random baselines, are in `patches/reg-replacement/RegConfigs.scala`. They use an 8-way D$ with the 16 KiB capacity of `LargeL1Config` (32 sets x 8 ways x 64 B), which matches the 8-way training traces:

| Config | Policy string | Notes |
|---|---|---|
| `Lru8WayConfig` | `lru` | Baseline |
| `ExactLru8WayConfig` | `lru-exact` | Must match `Lru8WayConfig` exactly |
| `Random8WayConfig` | `random` | Baseline |
| `LinRegMixedInt8Config` / `...Fp32...` | `linregmixed-int8` / `-fp32` | Linear, cross-workload, 5 features |
| `LinRegMcfInt8Config` / `...Fp32...` | `linregmcf-int8` / `-fp32` | Linear, mcf only, frequency only |
| `PolyMixedInt8Config` / `...Fp32...` | `polymixed-int8` / `-fp32` | Degree-2 polynomial, cross-workload |
| `PolyMcfInt8Config` / `...Fp32...` | `polymcf-int8` / `-fp32` | Degree-2 polynomial, mcf only |

All four models use the notebook's raw (unscaled) weights and evict the highest score.

Policy strings have the form `<model>-int8` or `<model>-fp32`. Models are defined in `RegWeights.scala`.

## Implementation

### Exact-fill patch (`dcache-exact-fill`)
- `rocket-chip.patch` edits `DCache.scala` and adds `FillAwareReplacement.scala`.
- Stock Rocket only tells the replacer about hits. The patch remembers the (set, way) of each fired cached Acquire, and the first hit on that (set, way) afterward is flagged `isInsert`. Permission upgrades and nacked or retried misses are not counted as insertions.
- Policies that mix in `FillAwareReplacement` get `get_next_state_touch(state, way, isInsert, isWrite)`. Other policies use the normal path.
- Debug trace, off by default: run the simulator with `+dcache_fill_trace=1` to print refill/insert events.

### Reg policy (`reg-replacement`)
A model is a list of terms with weights on raw hardware values: `score = sum(w_t * term_t)`, where a term is one feature, the product of two (`"frequency lru_rank"`) or a square (`"frequency^2"`). Empty ways are filled first (lowest index). Otherwise the way with the highest score (`evictHighest = true`) or the lowest is evicted, and ties go to the lower way. Constants that are the same for every way (the intercept, the scaler's mean, terms using only `set_pressure`) are dropped because they cannot change the victim.

| Feature | Range | Meaning |
|---|---|---|
| `recency` | 0-255 | Set accesses since the line was last touched |
| `frequency` | 0-15 | Hits since the line was loaded |
| `age` | 0-255 | Set accesses since the line was loaded |
| `lru_rank` | 0..ways-1 | 0 = most recently used |
| `last_reuse` | 0-255 | Set accesses between the line's last two touches (255 = none yet) |
| `set_pressure` | 0-15 | Per set: misses in the current 256-access window (tumbling window) |

The weights are the notebook's raw (unscaled) weights, so they apply directly to the hardware counter values. Every model's target is log2(future_reuse + 1), the predicted time to the next use, so the highest score is evicted (Belady). Intercepts and zero-weight terms are dropped.

| Model | Terms (raw weight) | int8 |
|---|---|---|
| `linregmixed` | frequency +0.590156, age -0.000538, lru_rank -0.143643, last_reuse +0.010527 (set_pressure +0.053780 dropped: same for every way) | 127, 0, -31, 2 |
| `linregmcf` | frequency -0.024550 | -127 |
| `polymixed` | lru_rank -0.0339095, recency·lru_rank -0.000319907, frequency² -0.173365, frequency·lru_rank +0.164122, frequency·set_pressure +0.0199733, age·lru_rank -0.000317274, last_reuse² +0.0000232518, last_reuse·set_pressure +0.000142620 | -25, 0, -127, 120, 15, 0, 0, 0 |
| `polymcf` | recency·frequency -0.0000979608, frequency·lru_rank -0.0000946822 | -127, -123 |

int8 scales by the largest weight, not by how large each term can get, so terms with tiny weights but large values round to 0. In `polymixed-int8`, `last_reuse^2` (up to about 1.5 in score) and three other terms are dropped. The fp32 builds keep every term.

Arithmetic:
- **int8**: weights scaled so the largest |w| is 127 and rounded, then an exact integer multiply-add.
- **fp32**: IEEE single precision with HardFloat. Products of inputs up to 8 bits wide are constant lookup tables built at elaboration. Wider products are converted and multiplied. Sums use HardFloat adders and ways are compared with HardFloat comparators.

Notes:
- Only the counters a model uses are stored. Elaboration prints each model's active terms, weights and state bits per set, and lists any dropped term.
- Only per-set use in the D$ is supported, and ways must be a power of two greater than 1.

## How to run

All commands run **inside the course container**. `/workspace/chipyard` is reset every time the container exits, so redo steps 2-3 each session.

1. Get the latest `main` on the host and start the container:
   ```bash
   git pull
   docker compose run --rm chipyard
   ```
   Startup links the `.scala` files under `student-work/` into Chipyard (it skips `patches/`, and skips any file whose name already exists in Chipyard).

2. Apply the patches (safe to re-run; it also applies `dcache-exact-fill`):
   ```bash
   bash /workspace/student-work/patches/reg-replacement/apply.sh
   ```
   To apply only the exact-fill patch, run `patches/dcache-exact-fill/apply.sh` instead. Both scripts delete the cached `chipyard.jar`, so the next build recompiles.

3. Build the benchmark once:
   ```bash
   cd /workspace/chipyard && source env.sh
   cd /workspace/course/benchmarks && make
   ```

4. Build a simulator, then run it (replace the config name):
   ```bash
   cd /workspace/chipyard/sims/verilator
   make CONFIG=LinRegMixedInt8Config
   ./simulator-chipyard.harness-LinRegMixedInt8Config /workspace/output/isp_bench.riscv
   ```
   The `quiz-run <Config>` shortcut runs the same simulator on the ISP benchmark.
   Confirm a config is visible with `make find-configs`.

5. Verify the patch before trusting any results:
   ```bash
   make CONFIG=Lru8WayConfig
   make CONFIG=ExactLru8WayConfig
   ```
   Run `isp_bench` on both. Cycle and miss counts must be identical. Any difference means the patch broke something. `--run-all` includes both.

6. Compare policies with `bash /workspace/student-work/patches/reg-replacement/apply.sh <option>`. Each option installs the patches, builds `isp_bench`, then builds and runs its configs, saving logs in `student-work/results/reg-<group>-<id>/`:
   - `--run-all`: every config, including `ExactLru8WayConfig`
   - `--run-baseline`: `Lru8WayConfig`, `Random8WayConfig`
   - `--run-linreg`: `linregmixed` and `linregmcf` (int8, fp32)
   - `--run-poly`: `polymixed` and `polymcf` (int8, fp32)

   Compare cycles and D$ misses.

7. Broader workloads: add `--workloads` to any `--run-*` command to run `isp_bench` plus the eight SPEC-like workloads in `student-work/benchmarks/` (graph analytics, pathfinding, compression, an interpreter running a compiler, discrete-event-style simulation, stencils) on each simulator, e.g. `PARALLEL=9 bash .../apply.sh --run-linreg --workloads`. Use `--run-baseline` (LRU and Random) to check that a workload is sensitive to replacement at all. Summarise with `python3 /workspace/student-work/benchmarks/scripts/parse_results.py <results dir>`. See [student-work/benchmarks/README.md](student-work/benchmarks/README.md).

## Changing weights or adding a model
Edit `patches/reg-replacement/RegWeights.scala` (add a `RegModel` and list it in `models`; weights must be on raw, unscaled feature values), add a config line in `RegConfigs.scala`, then re-run `apply.sh` and rebuild. Each new config is a full hardware rebuild, so batch changes where you can.

## Troubleshooting
- **Config not found**: rerun `apply.sh` (the symlink is lost on container exit), then `make find-configs`.
- **Edits not picked up**: the cached jar was not removed. `rm -f /workspace/chipyard/.classpath_cache/chipyard.jar` and rebuild.
- **`SKIPPED ... already exists in Chipyard`** at startup: two files share a name, so rename yours.
- **`unknown Replacement Policy type`** for a linreg config: the policy string must be a model name listed in `RegWeights.models` plus `-int8` or `-fp32` (e.g. `polymcf-fp32`), and `apply.sh` must have been re-run.
