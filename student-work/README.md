# Linear Regression Cache Replacement (ECE 562)

Student work for a linear-regression-based L1 D$ replacement policy on Rocket (Chipyard), compared against LRU and Random. Covers the latest `main` (commits `80fa00b` "integrate exact features from datasci training" and `dac974e` cleanup, plus the earlier `cc511e9` LRU/Random configs).

## What's new

| Item | Location | Purpose |
|---|---|---|
| LRU / Random configs | `cache-replacement/ReplacementConfigs.scala` | Baselines: `LruL1Config`, `RandomL1Config` |
| Exact-fill patch | `patches/dcache-exact-fill/` | Makes the D$ report true line insertions to the policy |
| Linreg policy | `patches/linreg-replacement/` | The regression-based replacement policy and its configs |
| `.gitignore` | repo root | Ignores `.metals/`, `.scala-build/`, `.bloop/`, `.bsp/`, `.vscode/` |

## Configurations

The baseline configs in `cache-replacement/ReplacementConfigs.scala` sit on `LargeL1Config` (16 KiB, 64 sets x 4 ways x 64 B): `LruL1Config` (`lru`), `RandomL1Config` (`random`) and `LruExactL1Config` (`lru-exact`).

The linreg configs in `patches/linreg-replacement/LinRegConfigs.scala` all use an 8-way D$ with the same 16 KiB capacity (32 sets x 8 ways x 64 B), which matches the 8-way training traces:

| Config | Policy string | Notes |
|---|---|---|
| `LinRegLru8WayConfig` | `lru` | Baseline |
| `LinRegExactLru8WayConfig` | `lru-exact` | Must match `LinRegLru8WayConfig` exactly |
| `LinRegRandom8WayConfig` | `random` | Baseline |
| `LinReg5RawInt8EightWayConfig` / `...Fp32...` | `linreg5raw-int8` / `-fp32` | Five-feature model, scaler folded in, evicts highest score |
| `LinRegMcfFrequencyInt8Config` / `...Fp32...` | `linreg_mcf_frequency-int8` / `-fp32` | mcf-trained, frequency only |
| `LinRegMixedPolyApproxInt8Config` / `...Fp32...` | `linreg_mixed_poly_approx-int8` / `-fp32` | Degree-2 polynomial (approximation) |
| `LinRegMcfPolyApproxInt8Config` / `...Fp32...` | `linreg_mcf_poly_approx-int8` / `-fp32` | Degree-2 polynomial, mcf-trained (approximation) |

Policy strings have the form `<model>-int8` or `<model>-fp32`. Models are defined in `LinRegWeights.scala`.

## Implementation

### Exact-fill patch (`dcache-exact-fill`)
- `rocket-chip.patch` edits `DCache.scala` and adds `FillAwareReplacement.scala`.
- Stock Rocket only tells the replacer about hits. The patch remembers the (set, way) of each fired cached Acquire, and the first hit on that (set, way) afterward is flagged `isInsert`. Permission upgrades and nacked or retried misses are not counted as insertions.
- Policies that mix in `FillAwareReplacement` get `get_next_state_touch(state, way, isInsert, isWrite)`. Other policies use the normal path.
- Debug trace, off by default: run the simulator with `+dcache_fill_trace=1` to print refill/insert events.

### Linreg policy (`linreg-replacement`)
A model is a list of terms with weights on raw hardware values: `score = sum(w_t * term_t)`, where a term is one feature or the product of two (`"frequency lru_rank"`). Empty ways are filled first (lowest index). Otherwise the way with the highest score (`evictHighest = true`) or the lowest is evicted, and ties go to the lower way. Constants that are the same for every way (the intercept, the scaler's mean, terms using only `set_pressure`) are dropped because they cannot change the victim.

| Feature | Range | Meaning |
|---|---|---|
| `recency` | 0-255 | Set accesses since the line was last touched |
| `frequency` | 0-15 | Hits since the line was loaded |
| `age` | 0-255 | Set accesses since the line was loaded |
| `lru_rank` | 0..ways-1 | 0 = most recently used |
| `last_reuse` | 0-255 | Set accesses between the line's last two touches (255 = none yet) |
| `set_pressure` | 0-15 | Per set: misses in the current 256-access window (tumbling window) |

`linreg5raw` uses the notebook's cross-workload Lasso weights (alpha 0.01). They were trained on StandardScaler features, so `LinRegWeights.fromStandardized` divides each weight by the scaler's `scale_` to get raw-value weights. The target is the predicted time to the next use, so the highest score is evicted.

| Feature | Trained (standardized) | scale_ | Raw weight | int8 |
|---|---:|---:|---:|---:|
| frequency | +0.289275 | 0.490166 | +0.590157 | 127 |
| age | -0.019032 | 35.394199 | -0.000538 | 0 |
| lru_rank | -0.329128 | 2.291288 | -0.143643 | -31 |
| last_reuse | +0.022885 | 2.173907 | +0.010527 | 2 |
| set_pressure | +0.064638 | 1.201895 | dropped | - |

The mcf-frequency and polynomial models are kept as they were run in `allmods`. They still evict the lowest score, and the polynomial models use standardized coefficients as raw weights.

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
   bash /workspace/student-work/patches/linreg-replacement/apply.sh
   ```
   To apply only the exact-fill patch and `LruExactL1Config`, run `patches/dcache-exact-fill/apply.sh` instead. Both scripts delete the cached `chipyard.jar`, so the next build recompiles.

3. Build the benchmark once:
   ```bash
   cd /workspace/chipyard && source env.sh
   cd /workspace/course/benchmarks && make
   ```

4. Build a simulator, then run it (replace the config name):
   ```bash
   cd /workspace/chipyard/sims/verilator
   make CONFIG=LinReg5RawInt8EightWayConfig
   ./simulator-chipyard.harness-LinReg5RawInt8EightWayConfig /workspace/output/isp_bench.riscv
   ```
   The `quiz-run <Config>` shortcut runs the same simulator on the ISP benchmark.
   Confirm a config is visible with `make find-configs`.

5. Verify the patch before trusting any results:
   ```bash
   make CONFIG=LruL1Config
   make CONFIG=LruExactL1Config
   ```
   Run `isp_bench` on both. Cycle and miss counts must be identical. Any difference means the patch broke something.

6. Compare policies: `bash /workspace/student-work/patches/linreg-replacement/apply.sh --run-standardization` builds and runs LRU and both `linreg5raw` configs; `--run-all` runs every linreg config. Compare cycles and D$ misses.

## Changing weights or adding a model
Edit `patches/linreg-replacement/LinRegWeights.scala` (add a `LinRegModel` and list it in `models`; use `fromStandardized` for weights trained on StandardScaler features), add a config line in `LinRegConfigs.scala`, then re-run `apply.sh` and rebuild. Each new config is a full hardware rebuild, so batch changes where you can.

## Troubleshooting
- **Config not found**: rerun `apply.sh` (the symlink is lost on container exit), then `make find-configs`.
- **Edits not picked up**: the cached jar was not removed. `rm -f /workspace/chipyard/.classpath_cache/chipyard.jar` and rebuild.
- **`SKIPPED ... already exists in Chipyard`** at startup: two files share a name, so rename yours.
- **`unknown LinReg model`**: the model name must be one listed in `LinRegWeights.models`, plus `-int8` or `-fp32`.
