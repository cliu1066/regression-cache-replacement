"""Train and evaluate L1D-matched linear replacement models (Rocket 32 x 8 D$).

Data: data/l1d/events/<trace>.csv from run_l1d.sh (ChampSim L1D, 32 sets x 8 ways).
Rows: l1d_replay.decisions() - hardware-exact features, 8 candidates per full-set
      miss, target log2(1 + min(future_reuse, cap)) in set accesses.
Fit:  OLS on raw features + intercept, every benchmark weighted equally (segments
      split their benchmark's weight). Optional --dagger N: N extra rounds that
      replay with the current model, relabel its decisions, and refit on the union,
      so the model also learns from cache states it creates itself.
Eval: replayed miss counts per benchmark for LRU, Random, Belady, every new model
      (fp32 and int8) on every benchmark, and the models already in RegWeights.scala.

Writes scripts/dpc3/l1d_models.json and scripts/dpc3/l1d_eval.md.
"""
import argparse
import json
import re
import sys
from collections import defaultdict
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import l1d_replay as R  # noqa: E402

GROUPS = {
    "l1dstream": ("vvadd, memcpy, mm, multiply",
                  ["410.bwaves", "433.milc", "470.lbm", "459.GemsFDTD"]),
    "l1dirreg": ("spmv", ["429.mcf", "445.gobmk", "450.soplex"]),
    "l1dbranch": ("qsort, rsort", ["403.gcc", "400.perlbench", "445.gobmk", "450.soplex"]),
}
FEATS = R.FEATURES

ap = argparse.ArgumentParser()
ap.add_argument("--events", type=Path, default=Path("data/l1d/events"))
ap.add_argument("--weights", type=Path, default=Path("student-work/patches/reg-replacement/RegWeights.scala"))
ap.add_argument("--out", type=Path, default=Path("scripts/dpc3"))
ap.add_argument("--cap", type=int, default=1024)
ap.add_argument("--dagger", type=int, default=0)
args = ap.parse_args()

traces = defaultdict(list)
for p in sorted(args.events.glob("*.csv")):
    traces[re.sub(r"-\d+B$", "", p.stem)].append(p)


def existing_models(path):
    """Parse RegModel(name, terms) blocks from RegWeights.scala."""
    src = path.read_text()
    out = {}
    for m in re.finditer(r'RegModel\(\s*name\s*=\s*"(\w+)",\s*terms\s*=\s*Seq\((.*?)\),\s*evictHighest\s*=\s*(\w+)', src, re.S):
        terms = [(t, float(w)) for t, w in re.findall(r'"([\w ^]+)"\s*->\s*([-+0-9.eE]+)', m.group(2))]
        if m.group(3) == "true":
            out[m.group(1)] = terms
    return out


def fit(benches, rounds):
    k = len(FEATS) + 1
    A = np.zeros((k, k)); c = np.zeros(k)
    policies = [None]
    coef = None
    for rnd in range(rounds + 1):
        if rnd > 0:
            policies.append(R.model_arrays(list(zip(FEATS, coef))))
        pol = policies[-1]
        for b in benches:
            for p in traces[b]:
                tr = R.load_trace(p)
                d = R.decisions(tr, "lru" if pol is None else "model", pol, cap=args.cap)
                if len(d["y"]) == 0:
                    continue
                w = 1.0 / (len(benches) * len(traces[b]) * len(d["y"]) * len(policies))
                Z = np.column_stack([np.ones(len(d["y"])), d["X"]])
                A += (Z * w).T @ Z
                c += (Z * w).T @ d["y"]
        beta = np.linalg.lstsq(A, c, rcond=None)[0]
        coef = beta[1:]
        print(f"  round {rnd}: " + ", ".join(f"{f} {v:+.4g}" for f, v in zip(FEATS, coef)), flush=True)
    return float(beta[0]), coef


models = {}
for name, (tests, benches) in GROUPS.items():
    print(f"fit {name} on {benches}", flush=True)
    b0, coef = fit(benches, args.dagger)
    varying = {f: float(v) for f, v in zip(FEATS, coef) if f != "set_pressure"}
    scale = 127 / max(abs(v) for v in varying.values())
    models[name] = dict(tests=tests, benchmarks=benches, intercept=b0,
                        weights={f: float(v) for f, v in zip(FEATS, coef)},
                        int8={f: int(round(v * scale)) for f, v in varying.items()})

# ------------------------------------------------------------------ evaluate
old = existing_models(args.weights)
old = {k: v for k, v in old.items() if not k.startswith("l1d")}
cands = {}
for n, m in models.items():
    terms = list(m["weights"].items())
    cands[f"{n}-fp32"] = R.model_arrays(terms)
    cands[f"{n}-int8"] = R.model_arrays(terms, int8=True)
for n, terms in old.items():
    cands[f"{n}-fp32"] = R.model_arrays(terms)

misses = defaultdict(lambda: defaultdict(int))
accesses = defaultdict(int)
for b in sorted(traces):
    for p in traces[b]:
        tr = R.load_trace(p)
        accesses[b] += len(tr[0])
        for pol in ["lru", "random", "belady"]:
            misses[b][pol] += R.simulate(tr, pol)
        for n, arr in cands.items():
            misses[b][n] += R.simulate(tr, "model", arr)
    print(f"eval {b}: LRU {misses[b]['lru']:,}  Belady {misses[b]['belady']:,}", flush=True)

benches = sorted(traces, key=lambda b: (b[0] == "6", b))
cols = ["lru", "random", "belady"] + list(cands)


def pct(b, col):
    return 100.0 * (misses[b][col] - misses[b]["lru"]) / misses[b]["lru"]


lines = ["# L1D replay evaluation (32 sets x 8 ways, hardware-exact counters)", "",
         "Miss change vs LRU (%, negative = fewer misses). `gap` = share of the LRU-to-Belady",
         "gap closed. Models are fp32 unless marked int8. Bold = model trained on that benchmark.", "",
         "| benchmark | accesses | LRU misses | Belady | Random | " + " | ".join(cols[3:]) + " |",
         "|---|---:|---:|---:|---:|" + "---:|" * (len(cols) - 3)]
for b in benches:
    row = [b, f"{accesses[b]:,}", f"{misses[b]['lru']:,}", f"{pct(b, 'belady'):+.1f}", f"{pct(b, 'random'):+.1f}"]
    for col in cols[3:]:
        base = col.rsplit("-", 1)[0]
        cell = f"{pct(b, col):+.1f}"
        gapden = misses[b]["lru"] - misses[b]["belady"]
        if gapden > 0:
            cell += f" ({100 * (misses[b]['lru'] - misses[b][col]) / gapden:.0f}%)"
        if base in models and b in models[base]["benchmarks"]:
            cell = f"**{cell}**"
        row.append(cell)
    lines.append("| " + " | ".join(row) + " |")
lines.append("")
lines.append("Cells show `miss change % (gap closed %)`.")

args.out.mkdir(parents=True, exist_ok=True)
(args.out / "l1d_eval.md").write_text("\n".join(lines) + "\n")
json.dump(dict(cap=args.cap, dagger=args.dagger, models=models,
               misses={b: dict(v) for b, v in misses.items()}, accesses=dict(accesses)),
          open(args.out / "l1d_models.json", "w"), indent=2)
print("\n".join(lines))
for n, m in models.items():
    print(f"\n{n}: intercept {m['intercept']:+.4f}  " + ", ".join(f"{f} {v:+.6g}" for f, v in m["weights"].items())
          + "\n   int8: " + ", ".join(f"{f} {v}" for f, v in m["int8"].items()))
