"""Compare counter setups and training objectives on the L1D replay.

Variants (per Chipyard test group):
  counters : plain (current RegReplacement) | burst (a touch of the line that is
             already MRU does not update frequency / last_reuse)
  model    : ols-linear   least squares on log2(1 + reuse), raw linear weights (current method)
             belady-linear  linear score trained to imitate Belady (softmax over the 8
                            candidates; target = the line(s) Belady would evict)
             belady-table   one lookup table per feature (bucketed), same objective
             belady-table3  tables on lru_rank, recency, frequency only (pruned counters)
Held-out test: every trace is split in time. Training rows come from decisions in
the first half; misses are counted only in the second half. Rows are LRU-policy
decisions, subsampled per trace; every benchmark gets equal total weight.

Writes scripts/dpc3/l1d_compare.md and l1d_compare.json.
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
    "stream": ("vvadd, memcpy, mm, multiply", ["410.bwaves", "433.milc", "470.lbm", "459.GemsFDTD"]),
    "irreg": ("spmv", ["429.mcf", "445.gobmk", "450.soplex"]),
    "branch": ("qsort, rsort", ["403.gcc", "400.perlbench", "445.gobmk", "450.soplex"]),
}
FEATS = ["recency", "frequency", "age", "lru_rank", "last_reuse"]   # set_pressure cannot change the victim
RANGE = {"recency": 256, "frequency": 16, "age": 256, "lru_rank": 8, "last_reuse": 256}
TIME_EDGES = np.array([0, 1, 2, 3, 4, 6, 8, 12, 16, 24, 32, 48, 64, 96, 128, 192, 255, 256])
MODELS = ["ols-linear", "belady-linear", "belady-table", "belady-table3"]

ap = argparse.ArgumentParser()
ap.add_argument("--events", type=Path, default=Path("data/l1d/events"))
ap.add_argument("--out", type=Path, default=Path("scripts/dpc3"))
ap.add_argument("--per-trace", type=int, default=40_000, help="decisions sampled per trace")
ap.add_argument("--cap", type=int, default=1024)
ap.add_argument("--iters", type=int, default=400)
args = ap.parse_args()
rng = np.random.default_rng(0)

traces = defaultdict(list)
for p in sorted(args.events.glob("*.csv")):
    traces[re.sub(r"-\d+B$", "", p.stem)].append(p)
_cache = {}


def trace(p):
    if p not in _cache:
        _cache.clear()
        _cache[p] = R.load_trace(p)
    return _cache[p]


def buckets(f):
    """Value -> bucket index for every possible value of feature f."""
    vals = np.arange(RANGE[f])
    if RANGE[f] == 256:
        return np.searchsorted(TIME_EDGES, vals, side="right") - 1
    return vals


BUCKET = {f: buckets(f) for f in FEATS}
NB = {f: int(BUCKET[f].max()) + 1 for f in FEATS}


def gather(benches, burst):
    """Sampled first-half decisions: X (rows x 5), y, Belady target, decision id, weight."""
    Xs, ys, ts, ws, ds = [], [], [], [], []
    dec0 = 0
    for b in benches:
        for p in traces[b]:
            tr = trace(p)
            d = R.decisions(tr, cap=args.cap, burst=burst, collect_until=len(tr[0]) // 2)
            nd = len(d["y"]) // 8
            if nd == 0:
                continue
            pick = np.sort(rng.choice(nd, min(nd, args.per_trace), replace=False))
            rows = (pick[:, None] * 8 + np.arange(8)).ravel()
            X = d["X"][rows][:, [0, 1, 2, 3, 4]]
            fut = d["future_reuse"][rows].reshape(-1, 8).astype(np.float64)
            fut[fut < 0] = np.inf                       # never reused = farthest
            t = (fut == fut.max(1, keepdims=True)).astype(np.float64)
            t /= t.sum(1, keepdims=True)
            Xs.append(X); ys.append(d["y"][rows]); ts.append(t.ravel())
            ws.append(np.full(len(rows), 1.0 / (len(benches) * len(traces[b]) * len(pick))))
            ds.append(np.repeat(np.arange(len(pick)) + dec0, 8)); dec0 += len(pick)
    return (np.concatenate(Xs), np.concatenate(ys), np.concatenate(ts),
            np.concatenate(ds), np.concatenate(ws))


def softmax_fit(score_grad, n_params, t, w, lr, l2=1e-4):
    """Adam on the listwise Belady-imitation loss. score_grad(theta) -> (scores, backprop)."""
    theta = np.zeros(n_params); m = np.zeros(n_params); v = np.zeros(n_params)
    for it in range(1, args.iters + 1):
        s, back = score_grad(theta)
        S = s.reshape(-1, 8)
        S = S - S.max(1, keepdims=True)
        P = np.exp(S); P /= P.sum(1, keepdims=True)
        wd = w.reshape(-1, 8)[:, 0] * 8               # weight per decision
        g_rows = ((P - t.reshape(-1, 8)) * wd[:, None]).ravel()
        g = back(g_rows) + l2 * theta
        m = 0.9 * m + 0.1 * g; v = 0.999 * v + 0.001 * g * g
        theta -= lr * (m / (1 - 0.9 ** it)) / (np.sqrt(v / (1 - 0.999 ** it)) + 1e-8)
    return theta


def to_table(weights=None, tables=None):
    """(6, 256) table for R.simulate(policy='table'); feature order matches the replay."""
    T = np.zeros((6, 256))
    for i, f in enumerate(FEATS):
        x = np.arange(RANGE[f])
        if weights is not None:
            T[i, :RANGE[f]] = weights.get(f, 0.0) * x
        elif f in tables:
            T[i, :RANGE[f]] = tables[f][BUCKET[f]]
    return T


def train(benches, burst):
    X, y, t, _, w = gather(benches, burst)
    out = {}
    # 1. OLS on log reuse (current method)
    Z = np.column_stack([np.ones(len(y)), X])
    beta = np.linalg.lstsq((Z * w[:, None]).T @ Z, (Z * w[:, None]).T @ y, rcond=None)[0]
    lin = dict(zip(FEATS, beta[1:]))
    out["ols-linear"] = dict(table=to_table(weights=lin), weights=lin)
    # 2. Belady-imitation, linear (standardized for optimization, reported raw)
    mu, sd = X.mean(0), X.std(0) + 1e-9
    Xs = (X - mu) / sd
    th = softmax_fit(lambda th: (Xs @ th, lambda g: Xs.T @ g), len(FEATS), t, w, lr=0.05)
    lin = dict(zip(FEATS, th / sd))
    out["belady-linear"] = dict(table=to_table(weights=lin), weights=lin)
    # 3./4. Belady-imitation, per-feature lookup tables
    for name, feats in [("belady-table", FEATS), ("belady-table3", ["recency", "frequency", "lru_rank"])]:
        offs, o = {}, 0
        for f in feats:
            offs[f] = o; o += NB[f]
        C = np.column_stack([offs[f] + BUCKET[f][X[:, FEATS.index(f)].astype(int)] for f in feats])
        th = softmax_fit(lambda th: (th[C].sum(1), lambda g: np.bincount(C.ravel(), np.repeat(g, C.shape[1]), o)),
                         o, t, w, lr=0.05)
        tabs = {f: th[offs[f]:offs[f] + NB[f]] - th[offs[f]:offs[f] + NB[f]].min() for f in feats}
        out[name] = dict(table=to_table(tables=tabs), tables={f: v.tolist() for f, v in tabs.items()})
    return out


# ------------------------------------------------------------------- run
models = {}
for g, (tests, benches) in GROUPS.items():
    for burst in (False, True):
        key = f"{g}/{'burst' if burst else 'plain'}"
        print("train", key, flush=True)
        for m, res in train(benches, burst).items():
            models[f"{key}/{m}"] = dict(burst=burst, **res)

misses = defaultdict(lambda: defaultdict(int))
for b in sorted(traces):
    for p in traces[b]:
        tr = trace(p)
        half = len(tr[0]) // 2
        for pol in ("lru", "random", "belady"):
            misses[b][pol] += R.simulate(tr, pol, count_from=half)
        for k, m in models.items():
            misses[b][k] += R.simulate(tr, "table", m["table"], burst=m["burst"], count_from=half)
    print(f"eval {b}", flush=True)


def pct(b, k):
    return 100.0 * (misses[b][k] - misses[b]["lru"]) / misses[b]["lru"]


def gap(b, k):
    den = misses[b]["lru"] - misses[b]["belady"]
    return 100.0 * (misses[b]["lru"] - misses[b][k]) / den if den > 0 else float("nan")


L = ["# L1D replay comparison: counters x training objective", "",
     "Held out in time: trained on decisions in the first half of each trace, misses counted in the",
     "second half. Cells: miss change vs LRU % (share of the LRU-to-Belady gap closed). Negative is better.",
     "`mean` is the unweighted mean over the group's benchmarks.", ""]
for g, (tests, benches) in GROUPS.items():
    L += [f"## {g} ({tests})", "",
          "| counters | model | " + " | ".join(benches) + " | mean |",
          "|---|---|" + "---:|" * (len(benches) + 1)]
    L.append("| | Belady | " + " | ".join(f"{pct(b, 'belady'):+.1f}" for b in benches)
             + f" | {np.mean([pct(b, 'belady') for b in benches]):+.1f} |")
    L.append("| | Random | " + " | ".join(f"{pct(b, 'random'):+.1f}" for b in benches)
             + f" | {np.mean([pct(b, 'random') for b in benches]):+.1f} |")
    for c in ("plain", "burst"):
        for m in MODELS:
            k = f"{g}/{c}/{m}"
            cells = [f"{pct(b, k):+.1f} ({gap(b, k):.0f}%)" for b in benches]
            L.append(f"| {c} | {m} | " + " | ".join(cells) + f" | {np.mean([pct(b, k) for b in benches]):+.1f} |")
    L.append("")

# cross-group matrix for the best variant of each group (by group mean)
best = {}
for g, (_, benches) in GROUPS.items():
    cand = [k for k in models if k.startswith(g + "/")]
    best[g] = min(cand, key=lambda k: np.mean([pct(b, k) for b in benches]))
allb = sorted(traces)
L += ["## Specialization: best variant of each group on every benchmark", "",
      "| model | " + " | ".join(b.split(".")[1] for b in allb) + " |",
      "|---|" + "---:|" * len(allb)]
for g, k in best.items():
    cells = []
    for b in allb:
        c = f"{pct(b, k):+.1f}"
        cells.append(f"**{c}**" if b in GROUPS[g][1] else c)
    L.append(f"| {k} | " + " | ".join(cells) + " |")
L += ["", "Bold = benchmark in that model's training group."]

args.out.mkdir(parents=True, exist_ok=True)
(args.out / "l1d_compare.md").write_text("\n".join(L) + "\n")
json.dump(dict(best=best, misses={b: dict(v) for b, v in misses.items()},
               models={k: {kk: vv for kk, vv in m.items() if kk != "table"} for k, m in models.items()}),
          open(args.out / "l1d_compare.json", "w"), indent=1, default=float)
print("\n".join(L))
