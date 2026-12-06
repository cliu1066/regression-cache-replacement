"""Fit one linear model per Chipyard test group from data/decisions/*.parquet.

Model: target = b + sum_f w_f * feature_f  (ordinary least squares, raw features)
Target: log2(1 + future_reuse), with reuse beyond the horizon (or never) capped at
        log2(1 + horizon), so "no reuse seen" means "far future".
Weights: every benchmark gets the same total sample weight, split evenly across
         its trace segments, so benchmarks with more segments or events do not
         dominate (handoff note 5).
lru_rank is converted to the hardware convention (0 = most recently used); the
replay in build_dataset.py numbers ways 0 = least recently used.

Fits are streamed (weighted normal equations) so the data never has to fit in RAM.
Writes data/models/dpc3_models.json and prints Scala RegModel blocks.
"""
import argparse
import json
import math
import re
from collections import defaultdict
from pathlib import Path

import numpy as np
import pyarrow.parquet as pq

FEATURES = ["recency", "frequency", "age", "lru_rank", "last_reuse", "set_pressure"]

# model name -> (Chipyard tests it targets, training benchmarks)
GROUPS = {
    "dpc3stream": (
        "vvadd, memcpy, mm, multiply: streaming/regular arrays, numeric reuse",
        ["410.bwaves", "433.milc", "470.lbm", "459.GemsFDTD"],
    ),
    "dpc3irreg": (
        "spmv: irregular, data-dependent accesses",
        ["429.mcf", "445.gobmk", "450.soplex"],
    ),
    "dpc3branch": (
        "qsort, rsort: branching, comparisons, less-regular access",
        ["403.gcc", "400.perlbench", "445.gobmk", "450.soplex"],
    ),
}

parser = argparse.ArgumentParser()
parser.add_argument("--decisions", type=Path, default=Path("data/decisions"))
parser.add_argument("--out", type=Path, default=Path("data/models/dpc3_models.json"))
parser.add_argument("--horizon", type=int, default=10_000)
parser.add_argument("--ways", type=int, default=8)
args = parser.parse_args()
CAP = math.log2(1 + args.horizon)


def benchmark_of(stem):
    return re.sub(r"-\d+B$", "", stem)


def load(path):
    t = pq.read_table(path, columns=FEATURES + ["target", "oracle_victim"])
    X = np.column_stack([t[f].to_numpy().astype(np.float64) for f in FEATURES])
    X[:, FEATURES.index("lru_rank")] = (args.ways - 1) - X[:, FEATURES.index("lru_rank")]
    y = t["target"].to_numpy(zero_copy_only=False)
    y = np.where(np.isnan(y.astype(np.float64)), CAP, y).astype(np.float64)
    oracle = t["oracle_victim"].to_numpy(zero_copy_only=False)
    return X, y, oracle


files = defaultdict(list)
skipped = []
for p in sorted(args.decisions.glob("*.parquet")):
    # traces whose working set fits in the replayed cache produce no decisions
    if pq.ParquetFile(p).metadata.num_rows == 0:
        skipped.append(p.stem)
        continue
    files[benchmark_of(p.stem)].append(p)
if skipped:
    print("skipped (no eviction decisions):", ", ".join(skipped))

results = {"_skipped_no_decisions": skipped}
for model, (tests, benches) in GROUPS.items():
    missing = [b for b in benches if not files.get(b)]
    if missing:
        raise SystemExit(f"{model}: no decision files for {missing}")

    k = len(FEATURES) + 1
    A = np.zeros((k, k)); c = np.zeros(k); sw = sy = syy = 0.0
    rows = 0
    for b in benches:
        for p in files[b]:
            X, y, _ = load(p)
            w = 1.0 / (len(benches) * len(files[b]) * len(y))  # benchmark-balanced
            Z = np.column_stack([np.ones(len(y)), X])
            A += (Z * w).T @ Z
            c += (Z * w).T @ y
            sw += w * len(y); sy += w * y.sum(); syy += w * (y * y).sum()
            rows += len(y)
    beta = np.linalg.solve(A, c)
    intercept, coef = beta[0], beta[1:]

    # per-benchmark evaluation on the training traces
    report = {}
    for b in benches:
        sse = sst = 0.0; hit = hit_lru = n_dec = 0
        ys = []
        for p in files[b]:
            X, y, oracle = load(p)
            pred = intercept + X @ coef
            sse += ((y - pred) ** 2).sum(); ys.append(y)
            # victim accuracy over decisions with a full oracle label (8 rows each)
            g = len(y) // args.ways
            o = oracle[: g * args.ways].reshape(g, args.ways)
            ok = ~np.array([[v is None for v in r] for r in o]).any(1) if o.dtype == object else np.ones(g, bool)
            o = o.astype(bool)
            s = pred.reshape(g, args.ways)
            lr = X[:, FEATURES.index("lru_rank")].reshape(g, args.ways)
            idx = np.arange(g)
            hit += o[idx, s.argmax(1)][ok].sum()          # evict highest score
            hit_lru += o[idx, lr.argmax(1)][ok].sum()     # LRU: oldest line
            n_dec += ok.sum()
        yy = np.concatenate(ys)
        sst = ((yy - yy.mean()) ** 2).sum()
        report[b] = dict(
            rows=int(len(yy)), r2=float(1 - sse / sst) if sst else None,
            victim_acc=float(hit / n_dec) if n_dec else None,
            lru_victim_acc=float(hit_lru / n_dec) if n_dec else None,
            oracle_decisions=int(n_dec),
        )

    varying = {f: float(w) for f, w in zip(FEATURES, coef) if f != "set_pressure"}
    scale = 127 / max(abs(w) for w in varying.values())
    results[model] = dict(
        tests=tests, benchmarks=benches,
        segments={b: [p.stem for p in files[b]] for b in benches},
        rows=rows, intercept=float(intercept),
        weights={f: float(w) for f, w in zip(FEATURES, coef)},
        int8={f: int(round(w * scale)) for f, w in varying.items()},
        per_benchmark=report,
    )

args.out.parent.mkdir(parents=True, exist_ok=True)
args.out.write_text(json.dumps(results, indent=2))
print(f"wrote {args.out}\n")

for model, r in results.items():
    if model.startswith("_"):
        continue
    print(f"== {model}  ({r['tests']})  rows={r['rows']:,}")
    for b, m in r["per_benchmark"].items():
        f3 = lambda v: "n/a" if v is None else f"{v:.3f}"
        print(f"   {b:15s} rows={m['rows']:>9,}  R2={f3(m['r2'])}  victim acc={f3(m['victim_acc'])}"
              f"  (LRU {f3(m['lru_victim_acc'])}, {m['oracle_decisions']:,} oracle decisions)")
    terms = ",\n".join(
        f'      "{f}"{" " * (12 - len(f))} -> {w: .17g}' for f, w in r["weights"].items() if w != 0
    )
    print(f"""
  lazy val {model} = RegModel(
    name  = "{model}",
    terms = Seq(
{terms}),
    evictHighest = true)
  // intercept {r['intercept']:+.6f}; int8: {", ".join(f"{f} {v}" for f, v in r['int8'].items())}
""")
