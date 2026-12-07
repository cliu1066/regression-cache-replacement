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
| `RankLinInt8Config` / `...Fp32...` | `ranklin-int8` / `-fp32` | Linear, per-set ranking loss |
| `RankPolyInt8Config` / `...Fp32...` | `rankpoly-int8` / `-fp32` | Degree-2 polynomial, per-set ranking loss |
| `Dpc3StreamInt8Config` / `...Fp32...` | `dpc3stream-int8` / `-fp32` | Linear, DPC-3 bwaves/milc/lbm/GemsFDTD (for vvadd, memcpy, mm, multiply) |
| `Dpc3IrregInt8Config` / `...Fp32...` | `dpc3irreg-int8` / `-fp32` | Linear, DPC-3 mcf/gobmk/soplex (for spmv) |
| `Dpc3BranchInt8Config` / `...Fp32...` | `dpc3branch-int8` / `-fp32` | Linear, DPC-3 gcc/perlbench/gobmk/soplex (for qsort, rsort) |
| `L1dStreamInt8Config` / `...Fp32...` | `l1dstream-int8` / `-fp32` | Linear, L1D-matched DPC-3, stream/numeric group |
| `L1dIrregInt8Config` / `...Fp32...` | `l1dirreg-int8` / `-fp32` | Linear, L1D-matched DPC-3, irregular group |
| `L1dBranchInt8Config` / `...Fp32...` | `l1dbranch-int8` / `-fp32` | Linear, L1D-matched DPC-3, branchy group |
| `DuelBranchInt8N1Config` / `...N2...` | `duel1-dpc3branch-int8` / `duel2-...` | Sampler set dueling, LRU vs `dpc3branch-int8`, 1 or 2 shadow sets |

Every model uses raw (unscaled) weights, so they apply directly to the hardware counter values, and evicts the highest score.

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

The weights are the notebook's raw (unscaled) weights, so they apply directly to the hardware counter values. The regression models' target is log2(future_reuse + 1), the predicted time to the next use, so the highest score is evicted (Belady). The ranking models (`ranklin`, `rankpoly`) are trained with a pairwise ranking loss over the ways of each set and have no intercept; they also evict the highest score. Intercepts and zero-weight terms are dropped.

| Model | Terms (raw weight) | int8 |
|---|---|---|
| `linregmixed` | frequency +0.590156, age -0.000538, lru_rank -0.143643, last_reuse +0.010527 (set_pressure +0.053780 dropped: same for every way) | 127, 0, -31, 2 |
| `linregmcf` | frequency -0.024550 | -127 |
| `polymixed` | lru_rank -0.0339095, recency·lru_rank -0.000319907, frequency² -0.173365, frequency·lru_rank +0.164122, frequency·set_pressure +0.0199733, age·lru_rank -0.000317274, last_reuse² +0.0000232518, last_reuse·set_pressure +0.000142620 | -25, 0, -127, 120, 15, 0, 0, 0 |
| `polymcf` | recency·frequency -0.0000979608, frequency·lru_rank -0.0000946822 | -127, -123 |
| `ranklin` | recency +0.00128857, frequency +2.28248, age -0.00348855, lru_rank -0.179975, last_reuse +0.0470977 | 0, 127, 0, -10, 3 |
| `rankpoly` | age -0.0000538153, lru_rank -0.316885, frequency² -0.719246, frequency·lru_rank +0.0253432, frequency·set_pressure +0.237428, lru_rank² +0.0439823, lru_rank·set_pressure -0.0139107, last_reuse² +0.0000830374 | 0, -56, -127, 4, 42, 8, -2, 0 |
| `dpc3stream` | recency +0.00131549, frequency -0.100847, age -0.00135295, lru_rank -0.0758909, last_reuse +0.00169801 (set_pressure +0.0314073 dropped) | 2, -127, -2, -96, 2 |
| `dpc3irreg` | recency +0.00101121, frequency +0.0617105, age -0.00254332, lru_rank -0.0560614, last_reuse +0.000902793 (set_pressure -0.0270412 dropped) | 2, 127, -5, -115, 2 |
| `dpc3branch` | recency +0.000219443, frequency +0.100899, age -0.00104936, lru_rank -0.0778445, last_reuse -0.000209049 (set_pressure -0.100659 dropped) | 0, 127, -1, -98, 0 |
| `l1dstream` | recency +0.0278699, frequency +0.138482, age -0.0234059, lru_rank +0.182043, last_reuse -0.00475958 (set_pressure +0.0363993 dropped) | 19, 97, -16, 127, -3 |
| `l1dirreg` | recency +0.0181049, frequency +0.0215701, age -0.0150535, lru_rank +0.147914, last_reuse +0.000700875 (set_pressure +0.0319062 dropped) | 16, 19, -13, 127, 1 |
| `l1dbranch` | recency +0.0187366, frequency +0.0604113, age -0.0171777, lru_rank +0.155503, last_reuse +0.000530549 (set_pressure -0.00576919 dropped) | 15, 49, -14, 127, 0 |

int8 scales by the largest weight, not by how large each term can get, so terms with tiny weights but large values round to 0. In `polymixed-int8`, `last_reuse^2` (up to about 1.5 in score) and three other terms are dropped. The fp32 builds keep every term.

Arithmetic:
- **int8**: weights scaled so the largest |w| is 127 and rounded, then an exact integer multiply-add.
- **fp32**: IEEE single precision with HardFloat. Products of inputs up to 8 bits wide are constant lookup tables built at elaboration. Wider products are converted and multiplied. Sums use HardFloat adders and ways are compared with HardFloat comparators.

Notes:
- Only the counters a model uses are stored. Elaboration prints each model's active terms, weights and state bits per set, and lists any dropped term.
- Only per-set use in the D$ is supported, and ways must be a power of two greater than 1.

## DPC-3 models (Chipyard test groups)

Scripts in `scripts/dpc3/` reproduce the training data for `dpc3stream`, `dpc3irreg` and `dpc3branch` on the host (not in the course container). Large files go in `data/` (gitignored).

| Chipyard test | Model | DPC-3 training traces |
|---|---|---|
| vvadd, memcpy, mm, multiply | `dpc3stream` | 410.bwaves, 433.milc, 470.lbm, 459.GemsFDTD |
| spmv | `dpc3irreg` | 429.mcf, 445.gobmk, 450.soplex |
| qsort, rsort | `dpc3branch` | 403.gcc, 400.perlbench, 445.gobmk, 450.soplex |

The streaming and numeric groups have the same training set, so they share one model.

1. Install the tools: `sudo apt install -y build-essential git curl zip unzip tar pkg-config cmake ninja-build python3-venv xz-utils`, then `python3 -m venv data/.venv && data/.venv/bin/pip install pyarrow numpy pandas`.
2. `scripts/dpc3/build_champsim.sh` clones ChampSim into `data/ChampSim` and builds it with the `llc_logger` LLC prefetcher module (`scripts/dpc3/llc_logger.json`: 2048 sets x 8 ways, LRU). The module logs every LLC access and issues no prefetches. The commit used is in `scripts/dpc3/champsim_commit.txt`.
3. `scripts/dpc3/pipeline.sh` downloads all 29 traces (`download_traces.sh`, checked with `xz -t`) and runs each one separately (`run_champsim.sh`: 1M warmup + 10M sim instructions). The outputs are `data/events/<trace>.csv` (`event_id,line_addr,pc,access_type,hit`), `data/results/<trace>.txt` and `data/decisions/<trace>.parquet`.
4. `build_dataset.py` replays each log in an LRU cache. On every miss to a full set it writes 8 candidate rows with the six features and the target log2(1 + future_reuse), capped at a 10,000-event horizon.
5. `data/.venv/bin/python scripts/dpc3/train_linear.py` fits one OLS model per group, with every benchmark weighted equally. It writes `data/models/dpc3_models.json` (a copy is in `scripts/dpc3/dpc3_models.json`) and prints the `RegModel` blocks.

Notes:
- The replay numbers `lru_rank` with 0 = LRU. The trainer flips it to the hardware convention (0 = MRU) before fitting.
- `400.perlbench-50B`, `403.gcc-48B` and `410.bwaves-945B` fit in the 1 MiB replayed LLC and produce no eviction decisions. gobmk produces only about 4K decisions, but it still gets its full benchmark weight.
- The features count LLC events, not accesses to one D$ set, and the training cache is an LLC that sees only L2 misses. In that stream, the most recently used line is usually reused last (for gcc, 75% of oracle victims are the MRU line), so all three models have a negative `lru_rank` weight and evict recently used lines. That may not carry over to Rocket's L1 D$, so compare against `Lru8WayConfig`.
- The `dpc3*` features are not hardware-matched. `build_dataset.py` defines them differently from `RegReplacement`:

  | Feature | `build_dataset.py` (training) | `RegReplacement` (hardware) |
  |---|---|---|
  | `frequency` | uses in the last 1,025 global events, the insert included, so never 0 | hits since the line was loaded; 0 at insert |
  | `last_reuse` | 0 until the line is reused | 255 on load |
  | `recency`, `age` | global LLC events | accesses to the line's set |
  | `set_pressure` | misses in a 1,024-event sliding window | misses in a 256-access tumbling window |

  So `dpc3branch` (and `DuelBranchInt8*`, which uses it as policy B) scores lines on a different scale from the one it was fitted on. Its hardware results are real measurements, but the fit and replay numbers don't describe the deployed policy. The `l1d*` models use `l1d_replay.py`, which follows the hardware rules exactly. To get a hardware-matched `dpc3` model, retrain from `l1d_replay.decisions()` on the LLC logs.

### L1D-matched models (`l1dstream`, `l1dirreg`, `l1dbranch`)

The LLC method trains on a different cache than the one the policy runs in. This version matches the training data to Rocket's D$:

1. `build_champsim.sh` also builds `bin/champsim_l1d`. Its L1D is 32 sets x 8 ways with LRU (`l1d_logger.json`), and the `cache_logger` module logs every L1D access. The build applies `champsim_once_per_access.patch`, because stock ChampSim re-runs the prefetcher hook every cycle a miss is retried, which duplicates log rows. The patch changes no simulation statistics.
2. `run_l1d.sh` writes `data/l1d/events/<trace>.csv`, with 1M warmup + 10M sim instructions per trace.
3. `l1d_replay.py` replays each log through a 32 x 8 cache using `RegReplacement`'s exact update rules: per-set access counters, the same saturation limits, `last_reuse` = 255 on load, the 256-access `set_pressure` window, and 0 = MRU. Empty ways fill first. It produces training rows, and it also counts misses for LRU, Random, Belady and any model, so models can be compared before a hardware build. Check: a model with only `lru_rank` gives exactly LRU's miss count.
4. `train_l1d.py` fits OLS on log2(1 + set accesses until next use, capped at 1024), with benchmarks weighted equally. It writes `scripts/dpc3/l1d_models.json` and `scripts/dpc3/l1d_eval.md`, which compares every model on every benchmark. `--dagger N` adds N rounds that relabel the model's own decisions and refit; 2 rounds helped only slightly.

Replayed L1D misses vs LRU (%; negative is better). The full table, including int8 and every older model, is in `scripts/dpc3/l1d_eval.md`:

| benchmark | LRU misses | Belady | Random | l1dstream | l1dirreg | l1dbranch | linregmixed | dpc3stream |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| 400.perlbench | 140,485 | -27.9 | +25.1 | +6.9 | -3.0 | -2.8 | +469.4 | +294.6 |
| 403.gcc | 839,215 | -12.9 | +0.5 | -5.0 | -3.3 | -3.2 | +76.3 | +8.1 |
| 410.bwaves | 612,420 | -23.4 | +58.9 | +5.2 | +164.1 | +134.6 | +572.6 | +424.2 |
| 429.mcf | 5,112,083 | -13.1 | +2.5 | +4.0 | -0.9 | -0.6 | +43.8 | +18.0 |
| 433.milc | 680,062 | -0.0 | +4.1 | +0.1 | +0.0 | -0.0 | +52.1 | +46.3 |
| 445.gobmk | 292,053 | -31.5 | +38.4 | +12.6 | +6.5 | +7.0 | +724.7 | +483.9 |
| 450.soplex | 1,125,426 | -12.0 | +5.4 | +6.0 | -0.1 | -0.1 | +99.1 | +71.8 |
| 459.GemsFDTD | 1,104,062 | -7.5 | +30.2 | +4.2 | +8.1 | +4.5 | +1146.8 | +533.3 |
| 470.lbm | 515,660 | -12.6 | +5.9 | +4.5 | +0.0 | -0.0 | +64.5 | +30.2 |

Takeaways:
- The LLC-trained and earlier models add 2% to over 1,000% more misses on the L1D. They evict recently used lines, which suits an LLC but not an L1.
- The L1D models put positive weight on `lru_rank`, plus `frequency` (a line already touched many times is likely done) and `recency`. They beat LRU on gcc (-3 to -5%), perlbench (-3%) and mcf (-1%), and lose on gobmk (+6-13%), bwaves and GemsFDTD.
- `l1dstream` loses on its own training benchmarks. Least squares predicts reuse distance, which is not the same as choosing the right victim. Possible fixes: a ranking loss, or searching the weights directly for the fewest replayed misses (LRU is one point in that weight space).
- milc has no headroom: Belady equals LRU.

### Counter and objective comparison (`compare_l1d.py`)

`compare_l1d.py` tests two counter setups against four training methods for each group. The split is in time: each model trains on the first half of every trace, and misses are counted on the second half. The full tables are in `scripts/dpc3/l1d_compare.md`.

- Counters:
  - plain: the current counters.
  - burst: a touch of the line that is already MRU does not update `frequency` or `last_reuse`.
- Methods:
  - least squares on log reuse distance (the current method).
  - a linear score trained to imitate Belady (softmax over the 8 candidates).
  - per-feature lookup tables with the same objective.
  - lookup tables on `recency`, `frequency` and `lru_rank` only.

Results (mean miss change vs LRU over the group's benchmarks; Belady: stream -11.1%, irreg -19.0%, branch -20.6%):
- Least squares on the plain counters is still the best or close to it: irreg +2.1%, branch +0.2%, and wins on gcc -3.0%, perlbench -2.0%, mcf -1.0%. Nothing beats LRU on every benchmark.
- Imitating Belady's victim usually makes things worse, by up to +300%. Belady's victim is often the MRU line (96% of decisions in `gcc-16B`, where lines are written once), so the model learns to evict MRU lines. That is very costly when the MRU line is still in use, and the objective does not count how bad a wrong choice is.
- The burst filter changes the counters a lot (on gcc, mean `frequency` drops from 7.0 to 0.05), but the effect on misses is mixed: best stream variant (+0.0% with Belady-linear) and gcc -5.6% with least squares, worse elsewhere.
- Lookup tables add flexibility but make the Belady objective's problem worse.
- Belady's headroom is 11-21%, but these counters cannot tell a dead MRU line from a live one. Hawkeye, SHiP and Mockingjay get that signal from the PC.

### Replaying isp_bench itself (`scripts/isp/`)

The same replay can run your RISC-V benchmark. It gives D$ misses per phase for every model in `RegWeights.scala` in seconds, without a hardware build.

1. In the container, record every committed instruction with its memory address. `student-work/` is the only folder shared with the host; `student-work/traces/` is gitignored:
   ```bash
   cd /workspace/chipyard && source env.sh
   mkdir -p /workspace/student-work/traces
   spike --log-commits /workspace/output/isp_bench.riscv 2> /workspace/student-work/traces/isp_bench.commits
   ```
2. On the host, convert the log to an access trace. Phases are cut at the paired `csrr mcycle` reads in `BENCH_BEGIN`/`BENCH_END`, so they match the cycle windows the benchmark reports:
   ```bash
   data/.venv/bin/python scripts/isp/spike_to_csv.py student-work/traces/isp_bench.commits student-work/traces/isp_bench.csv
   ```
3. Replay it. `--hw-logs` puts the measured `dc_miss` in parentheses next to each replayed value:
   ```bash
   data/.venv/bin/python scripts/isp/replay_isp.py student-work/traces/isp_bench.csv --hw-logs student-work/results --out scripts/isp/isp_replay.md
   ```

Notes:
- Spike runs the program in order with no timing, so the replay sees the same order of accesses Rocket's in-order pipeline issues. It does not model the delay before a missed line arrives.
- Result (`scripts/isp/isp_replay.md`): replayed misses match the measured `dc_miss` within about 1% for every config and phase that has a hardware log, including the polynomial models. Totals vs LRU: Belady -39.0%, `dpc3branch-int8` -28.0% (measured -29.0%, see below), `ranklin-fp32` -23.2%, `linregmixed-int8` -22.9%, `dpc3irreg-int8` -21.1% (fewer misses than LRU in every phase but `bgmodel`), `l1d*` +6.5% to +11.6%.
- A synthetic `bgmodel` stream built from the C loop already matches the hardware LRU result (4,119 replayed vs 4,123 measured) and confirms the thrashing. `ring[8][4096]` frames are 4 KiB apart, so the 8 frames of a grid point share a set, and grid points `g` and `g + 32` share it too: 16 lines cycle through each 8-way set. Belady gets about 2,300 misses.

### rsort with D$ miss counters (`course/benchmarks/rsort_bench.c`)

The riscv-tests binaries only print `mcycle` and `minstret`. `rsort_bench` is the same rsort kernel and data set, timed with the `hpm.h`/`metrics.h` harness, so it prints the isp_bench table (`warmup` and `rsort` phases, with `dc_miss`). `apply.sh` rebuilds course benchmarks automatically:

```bash
bash /workspace/student-work/patches/reg-replacement/apply.sh --run-duel /workspace/output/rsort_bench.riscv
```

Hardware (`--run-duel`, results `reg-duel-KHst7E`; replay prediction in parentheses). All configs retire the same instructions and print the same CHECKSUM and VERIFY,ok:

| Config | `warmup` dc_miss | `rsort` dc_miss | `rsort` cycles | vs LRU | CPI |
|---|---:|---:|---:|---:|---:|
| `Lru8WayConfig` | 748 (723) | 487 (481) | 203,407 | | 1.189 |
| `Dpc3BranchInt8Config` | 1,285 (1,259) | 1,806 (1,836) | 244,764 | +20.3% | 1.430 |
| `DuelBranchInt8N1Config` | 748 (723) | 487 (481) | 203,407 | 0.0% | 1.189 |
| `DuelBranchInt8N2Config` | 763 (732) | 487 (481) | 203,407 | 0.0% | 1.189 |

- The replay is within 4% on every cell. Belady would get 236 misses in `rsort`.
- The static model's 1,319 extra misses cost 41,357 cycles, about 31 cycles each. That matches the earlier estimate from `mcycle` alone (about 30).
- Duel N1 is identical to LRU in both phases: the sampler never switched. N2 switched briefly in `warmup` (+15 misses, +475 cycles) and was back on LRU for the timed sort.

### Why an LLC-trained model wins on isp_bench (`scripts/isp/reuse_profile.py`)

Hardware (`--run-dpc3`, isp_bench, LRU = 4,231 misses / 1,560,157 cycles):

| Config | D$ misses | vs LRU | Replay predicted | Cycles | vs LRU |
|---|---:|---:|---:|---:|---:|
| `Dpc3BranchInt8Config` | 3,003 | -29.0% | 3,042 | 1,542,976 | -1.10% |
| `Dpc3BranchFp32Config` | 3,219 | -23.9% | 3,201 | 1,551,223 | -0.57% |
| `Dpc3IrregFp32Config` | 3,538 | -16.4% | 3,442 | 1,548,292 | -0.76% |
| `Dpc3IrregInt8Config` | 3,684 | -12.9% | 3,336 | 1,552,292 | -0.50% |
| `Dpc3StreamInt8Config` | 14,693 | +247% | 14,680 | 1,836,893 | +17.7% |
| `Dpc3StreamFp32Config` | 14,794 | +250% | 14,916 | 1,838,169 | +17.8% |

`Dpc3BranchInt8Config` is the best measured config so far (RankLinFp32: 3,266 misses, 1,551,599 cycles). The replay is within 3% for five of the six configs; the exception is `Dpc3IrregInt8` in `vfilter` (319 measured vs 19 replayed), where its scores are nearly tied across ways. Each avoided miss saves only about 14 cycles, because most of Rocket's misses here hit in L2.

The model was trained on LLC traces, not L1. It wins because of the rule it learned, not the cache level it came from. After int8 rounding its score is `127*frequency - 98*lru_rank - age` (evict highest). For lines not hit since they were loaded, that evicts the most recently used, youngest line and protects older ones: thrash-resistant, MRU-style eviction (as in LIP/BIP). LLC traces teach this because a line the core just used is served by L1/L2, so its next LLC access is far away.

![Per-set stack distance](docs/figures/reuse_profile.png)

The figure measures per-set stack distance (distinct lines in the same set since the last use) for each stream in its own geometry. With 8 ways, LRU hits below 8. A policy that protects a fixed subset of lines can recover misses at distance 8-15, but not much beyond 16.

| Stream | LRU reuse misses at distance 8-15 | 16-63 | 64+ |
|---|---:|---:|---:|
| isp_bench L1, `bgmodel` | 84% | 16% | 0% |
| isp_bench L1, all phases | 73% | 27% | 0% |
| SPEC L1 (DPC-3, 32x8) | 11% | 28% | 61% |
| SPEC LLC (DPC-3, 2048x8) | 47% | 46% | 7% |

isp_bench's L1 misses look like an LLC stream, not like SPEC's L1 stream. That is why the L1-matched models (trained on SPEC L1, LRU-like weights) lose on isp_bench and the LLC-trained models win. The design rule: choose training traces whose reuse-distance profile matches the target workload, not the ones from the same cache level. The same profile explains why no single static policy is safe everywhere, which motivates set dueling below.

Run `data/.venv/bin/python scripts/isp/reuse_profile.py` (about 4M accesses per SPEC trace, every benchmark weighted equally). It writes `docs/figures/reuse_profile.{png,svg}` and `scripts/isp/reuse_profile.json`, with per-benchmark numbers.

### Set dueling (`scripts/isp/duel_isp.py`)

Two policies compete, and the cache follows whichever misses less. Both share the same per-line counters; only the score weights differ. The replay models two designs:
- **DIP-style leader sets:** k real sets always run policy A and k always run B; a PSEL counter picks the policy for the rest. In a 32-set cache the leaders are 3-25% of the cache, and they keep running the losing policy. On isp_bench, LRU vs `ranklin-fp32` reaches -25.8% (vs -23.2% for RankLin alone), but every pair is worse than LRU on SPEC (up to +144%).
- **Sampler:** n sets get a shadow copy (tags and counters, no data) for each policy. Shadow misses drive PSEL, and every real set follows the winner, so no real set runs the losing policy.

Results (`scripts/isp/duel_replay.md`, PSEL = 3 bits):

| Design | isp_bench vs LRU | Worst SPEC benchmark vs LRU |
|---|---:|---:|
| `dpc3branch-int8` alone | -28.0% | +1,168% |
| `ranklin-fp32` alone | -23.2% | +1,139% |
| Sampler LRU vs `dpc3branch-int8`, 1 shadow set | -30.8% | +0.09% |
| Sampler LRU vs `dpc3branch-int8`, 2 shadow sets | -31.9% | +0.05% |
| Sampler LRU vs `dpc3branch-int8`, 8 shadow sets | -32.9% | +0.24% |
| Belady (ideal) | -39.0% | |

- A small PSEL (3-4 bits) works best: it switches within a phase boundary. 8-10 bit counters react too slowly and lose the `detect` gain.
- Per phase (2 shadow sets): LRU's result on `gain`, `vfilter`, `downscale` and `detect`, plus `bgmodel` at 2,750 misses (LRU 4,121).
- The pair, n and PSEL width were chosen on isp_bench; the SPEC traces only checked that nothing gets worse.
- On the stock riscv-tests benchmarks (`scripts/isp/rvtests_replay.md`), only spmv and rsort have misses a policy can save. Static `dpc3branch-int8` turns rsort's 491 LRU misses into 1,903; the 1-shadow-set sampler stays at LRU (491) on every test.
- Hardware cost with 2 shadow sets and a 21-bit tag (32-bit physical addresses): about 2 x 8 x (21 + 4) bits for the LRU shadows plus 2 x 8 x (21 + 16) bits for the model shadows, about 1 Kbit, plus a 3-bit PSEL. The DCache must send the set index and tag of accesses to the sampled sets to the sampler, and broadcast PSEL to the policy. That is more DCache plumbing than the exact-fill patch.

### Sampler duel in hardware (`RegDuel.scala`, branch `sampler-duel`)

`DuelBranchInt8N1Config` and `DuelBranchInt8N2Config` implement the sampler design above: true LRU (policy A) vs `dpc3branch-int8` (policy B), 3-bit PSEL, with 1 or 2 shadow sets.

- **Real sets** keep the `dpc3branch-int8` counters exactly as `Dpc3BranchInt8Config` does. Both policies read the same state; only the victim differs. LRU picks the way with `lru_rank = 7`, the model picks the highest score, and both fill an empty way first.
- **Shadow sets** (set 0 for N1; sets 0 and 16 for N2) each get two copies of tags + counters, no data: one copy run by LRU and one by the model. Every access to a sampled set also accesses both copies. A miss only in the LRU copy moves PSEL up; a miss only in the model copy moves it down. All real sets use the model while PSEL > 4.
- **DCache hook:** `apply.sh` adds one line to the exact-fill block in `DCache.scala`. It passes the access that updates the replacement state (`s2_repl_hit`), its set index and its physical line address to `observe()`. A miss is seen once, when its replay hits the refilled line. The line is removed before the exact-fill patch's reapply check and added back after, so `apply.sh` stays safe to rerun.
- **Cost:** 21-bit tags (32-bit physical addresses) + 16 counter bits per way (valid, rank, frequency, age): 2 x 8 x 37 = 592 bits per shadow set, plus 3 bits of PSEL. N1 = 595 bits, N2 = 1,187 bits.
- **Debug:** run the simulator with `+duel_trace=1` to print every policy switch with the PSEL value, or `+duel_trace=2` to also print every access to a sampled set (PSEL before the update) for `scripts/isp/check_duel_trace.py`.
- **Replay timing differs from the RTL.** `l1d_replay.sampled_duel()` updates PSEL from a sampled access's shadow outcome and then picks that same access's real victim with the new PSEL. In hardware the victim is chosen at the miss, and `observe()` updates PSEL only later, when the replay hits the refilled line. So near the midpoint, the replay can switch policy one sampled miss earlier than the RTL. This is too small to explain the `detect` gap below (405 vs 50), but account for it when comparing traces.
- Policy strings are `duel<n>-<model>-int8|fp32`, so other pairs need only a new config line. Policy A is always LRU.

Hardware (`--run-duel`; results `reg-duel-fvXYjY` for isp_bench, `reg-duel-hj0JF9` for rsort):

| Config | isp_bench D$ misses | vs LRU | isp_bench cycles | vs LRU | rsort mcycle | vs LRU |
|---|---:|---:|---:|---:|---:|---:|
| `Lru8WayConfig` | 4,231 | | 1,560,157 | | 209,662 | |
| `Dpc3BranchInt8Config` | 3,003 | -29.0% | 1,542,976 | -1.10% | 251,631 | +20.0% |
| `DuelBranchInt8N1Config` | 3,287 | -22.3% | 1,552,148 | -0.51% | 209,662 | 0.00% |
| `DuelBranchInt8N2Config` | 3,262 | -22.9% | 1,551,814 | -0.53% | 211,244 | +0.75% |

Per isp_bench phase (D$ misses; replay prediction for N1 in parentheses):

| Config | gain | vfilter | downscale | bgmodel | detect |
|---|---:|---:|---:|---:|---:|
| LRU | 1 | 62 | 15 | 4,123 | 30 |
| `Dpc3BranchInt8` | 46 | 49 | 16 | 2,874 | 18 |
| Duel N1 | 0 (0) | 136 (61) | 35 (15) | 2,711 (2,798) | 405 (50) |
| Duel N2 | 0 (0) | 136 (61) | 35 (15) | 2,685 (2,750) | 406 (51) |

- **rsort: works as designed.** N1 runs exactly as LRU (same cycle count), while the static model is 20% slower. The sampler protects workloads that want LRU.
- **isp_bench `bgmodel`: works as designed.** The duel switches to the model and beats both LRU and the static model there.
- **isp_bench `detect`: does not match the replay.** In the replay, shadow set 0 sees the model's bad case in `detect` (64 shadow misses for the model, 2 for LRU) and PSEL drops from 7 to 0 within the phase, so `detect` stays near LRU (50). On hardware `detect` has 405 misses, the model's bad case (static `Dpc3BranchFp32` also has 406). So PSEL stayed on the model there. Every other phase-level replay was within a few percent, so the hardware sampler is seeing a different access stream than the replay, or it has a bug.
- **Next step:** `+duel_trace=2` prints every access to a sampled set with both shadow outcomes and PSEL, and `scripts/isp/check_duel_trace.py` compares that with the replay access by access:
  ```bash
  bash /workspace/student-work/patches/reg-replacement/apply.sh   # installs the trace-level RegDuel.scala
  cd /workspace/chipyard/sims/verilator && make CONFIG=DuelBranchInt8N1Config -j4
  ./simulator-chipyard.harness-DuelBranchInt8N1Config +duel_trace=2 /workspace/output/isp_bench.riscv > /workspace/student-work/traces/duel_n1.trace
  ```
  ```bash
  data/.venv/bin/python scripts/isp/check_duel_trace.py student-work/traces/duel_n1.trace --shadows 1
  ```

Run all four on a benchmark with:
```bash
bash /workspace/student-work/patches/reg-replacement/apply.sh --run-duel [PROGRAM.riscv]
```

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

6. Compare policies with `bash /workspace/student-work/patches/reg-replacement/apply.sh <option> [PROGRAM.riscv ...]`. Each option installs the patches, rebuilds the course benchmarks, then builds each of its configs once and runs it on every program given (default `/workspace/output/isp_bench.riscv`), saving logs in `student-work/results/reg-<group>-<id>/`:
   - `--run-all`: every config, including `ExactLru8WayConfig`
   - `--run-baseline`: `Lru8WayConfig`, `Random8WayConfig`
   - `--run-linreg`: `linregmixed` and `linregmcf` (int8, fp32)
   - `--run-poly`: `polymixed` and `polymcf` (int8, fp32)
   - `--run-ranking`: `ranklin` and `rankpoly` (int8, fp32)
   - `--run-dpc3`: `dpc3stream`, `dpc3irreg`, `dpc3branch` (int8, fp32)
   - `--run-l1d`: `l1dstream`, `l1dirreg`, `l1dbranch` (int8, fp32)
   - `--run-l1d-int8`: the three `l1d*` models, int8 only
   - `--run-duel`: `Lru8WayConfig`, `Dpc3BranchInt8Config` and both sampler duels (`DuelBranchInt8N1Config`, `DuelBranchInt8N2Config`)
   - `--run-compare`: `Lru8WayConfig`, `Random8WayConfig`, `L1dStreamInt8Config`, `Dpc3BranchInt8Config` and both sampler duels

   Compare cycles and D$ misses.

7. Broader workloads: add `--workloads` to any `--run-*` command to run `isp_bench` plus the eight SPEC-like workloads in `student-work/benchmarks/` (graph analytics, pathfinding, compression, an interpreter running a compiler, discrete-event-style simulation, stencils) on each simulator, e.g. `PARALLEL=9 bash .../apply.sh --run-linreg --workloads`. Use `--run-baseline` (LRU and Random) to check that a workload is sensitive to replacement at all. Summarise with `python3 /workspace/student-work/benchmarks/scripts/parse_results.py <results dir>`. See [student-work/benchmarks/README.md](student-work/benchmarks/README.md).

## Course benchmarks (`course/benchmarks/`)

`make` builds every benchmark into `/workspace/output/<name>.riscv` (plus a `.dump` with `make dump`). Each prints a per-phase table (`cycles`, `instret`, ..., `dc_miss`) from the `hpm.h`/`metrics.h` harness. The riscv-tests ports keep the original kernel and data set; only the timing harness differs. Each port has a `warmup` phase (the riscv-tests PREALLOCATE step), then the timed kernel, and prints `VERIFY,ok` when the result matches the reference.

| Benchmark | Timed phase | Data | Responds to the replacement policy? |
|---|---|---|---|
| `isp_bench` | `gain`, `vfilter`, `downscale`, `bgmodel`, `detect` | image pipeline | Yes, mainly `bgmodel` (16 lines cycle through each 8-way set) |
| `rsort_bench` | `rsort` (radix sort) | 2,048 keys | Yes: the LLC-trained models lose badly here |
| `qsort_bench` | `qsort` | 2,048 keys | Barely: LRU has 4 misses |
| `memcpy_bench` | `memcpy` | 4,000 ints (16 KB in, 16 KB out) | Yes: LRU thrashes; `dpc3*` models cut misses about 44% |
| `vvadd_bench` | `vvadd` | 300 ints | No: 0 misses under LRU (fits in the 16 KiB D$) |
| `multiply_bench` | `multiply` | 100 int pairs | No: 0 misses under every policy |

Hardware results for the last four are in `student-work/results/reg-gapfill-*`.

## Changing weights or adding a model
Edit `patches/reg-replacement/RegWeights.scala` (add a `RegModel` and list it in `models`; weights must be on raw, unscaled feature values), add a config line in `RegConfigs.scala`, then re-run `apply.sh` and rebuild. Each new config is a full hardware rebuild, so batch changes where you can.

## Troubleshooting
- **Config not found**: rerun `apply.sh` (the symlink is lost on container exit), then `make find-configs`.
- **Edits not picked up**: the cached jar was not removed. `rm -f /workspace/chipyard/.classpath_cache/chipyard.jar` and rebuild.
- **`SKIPPED ... already exists in Chipyard`** at startup: two files share a name, so rename yours.
- **`unknown Replacement Policy type`** for a linreg config: the policy string must be a model name listed in `RegWeights.models` plus `-int8` or `-fp32` (e.g. `polymcf-fp32`), and `apply.sh` must have been re-run.
