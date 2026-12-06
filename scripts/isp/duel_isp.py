"""Set dueling (DIP-style) between two replacement policies, replayed on isp_bench.

Both policies share the same per-line counters; only the score weights differ.
k leader sets run policy A, k run policy B; a PSEL counter of `bits` bits goes up
on a miss in an A leader and down on a miss in a B leader, and the other sets
follow B while PSEL is above its midpoint. Leaders are spread evenly:
A = {0, 2s, 4s, ...}, B = {s, 3s, ...} with s = 32 / (2k).

  python duel_isp.py data/isp/isp_bench.csv [--spec data/l1d/events]

Prints per-phase misses for every pair and setting, the best settings, and with
--spec the totals on the DPC-3 L1D traces for the best setting of each pair.
"""
import argparse
import re
import sys
from collections import defaultdict
from pathlib import Path

import numpy as np
import pandas as pd

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "dpc3"))
import l1d_replay as R  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("trace", type=Path)
ap.add_argument("--weights", type=Path,
                default=Path(__file__).resolve().parents[2] / "student-work/patches/reg-replacement/RegWeights.scala")
ap.add_argument("--spec", type=Path, help="folder of DPC-3 L1D event CSVs for a generality check")
ap.add_argument("--out", type=Path, default=Path(__file__).resolve().parent / "duel_replay.md")
args = ap.parse_args()

src = args.weights.read_text()
W = {m.group(1): [(t, float(w)) for t, w in re.findall(r'"([\w ^]+)"\s*->\s*([-+0-9.eE]+)', m.group(2))]
     for m in re.finditer(r'RegModel\(\s*name\s*=\s*"(\w+)",\s*terms\s*=\s*Seq\((.*?)\),\s*evictHighest', src, re.S)}


def table(name):
    if name == "lru":
        return R.LRU_TABLE
    model, q = name.rsplit("-", 1)
    return R.linear_table(W[model], int8=(q == "int8"))


PAIRS = [("lru", "ranklin-fp32"), ("lru", "ranklin-int8"), ("lru", "linregmixed-int8"),
         ("lru", "dpc3branch-int8"), ("lru", "dpc3branch-fp32"), ("lru", "dpc3irreg-int8"),
         ("dpc3irreg-int8", "dpc3branch-int8"), ("dpc3irreg-int8", "ranklin-fp32")]
LEADERS = [1, 2, 4]
BITS = [3, 4, 6, 8, 10]


def leader_sets(k, sets=32):
    s = sets // (2 * k)
    return [2 * m * s for m in range(k)], [(2 * m + 1) * s for m in range(k)]


df = pd.read_csv(args.trace, usecols=["line_addr", "phase"], keep_default_na=False)
tr = R.trace_from_lines(df["line_addr"].to_numpy())
ph = df["phase"].to_numpy()
phases = [p for p in dict.fromkeys(ph) if p]
win = {p: (int(np.flatnonzero(ph == p)[0]), int(np.flatnonzero(ph == p)[-1]) + 1) for p in phases}


def per_phase(fn):
    return {p: fn(a, b) for p, (a, b) in win.items()}


lru = per_phase(lambda a, b: R.simulate(tr, "lru", count_from=a, count_to=b))
lru_tot = sum(lru.values())
L = ["# Set dueling on isp_bench (L1D replay, 32 x 8)", "",
     "Misses counted inside each phase window. `k` = leader sets per policy, `bits` = PSEL width.", "",
     "| A | B | k | bits | " + " | ".join(phases) + " | total | vs LRU |",
     "|---|---|---:|---:|" + "---:|" * (len(phases) + 2)]


def row(a, b, k, bits, res):
    tot = sum(res.values())
    return (f"| {a} | {b} | {k} | {bits} | " + " | ".join(str(res[p]) for p in phases)
            + f" | {tot} | {100 * (tot - lru_tot) / lru_tot:+.1f}% |")


singles = {}
for name in sorted({n for pr in PAIRS for n in pr}):
    T = table(name)
    singles[name] = per_phase(lambda a, b: R.simulate(tr, "table", T, count_from=a, count_to=b))
    L.append(row(name, "-", "-", "-", singles[name]))
best = {}
for a, b in PAIRS:
    Ta, Tb = table(a), table(b)
    ideal = {p: min(singles[a][p], singles[b][p]) for p in phases}
    L.append(row(a, b, "ideal", "per phase", ideal))
    for k in LEADERS:
        for bits in BITS:
            res = per_phase(lambda s0, s1: R.duel(tr, Ta, Tb, leader_sets(k), bits, count_from=s0, count_to=s1))
            L.append(row(a, b, k, bits, res))
            tot = sum(res.values())
            if (a, b) not in best or tot < best[(a, b)][0]:
                best[(a, b)] = (tot, k, bits, res)

# ---- sampler: shadow copies of n sets per policy vote; all real sets follow the winner
pid = np.full(len(ph), -1, np.int64)
for i, p in enumerate(phases):
    a0, b0 = win[p]
    pid[a0:b0] = i
SHADOWS = [1, 2, 4, 8]
best_s = {}
L += ["", "## Sampler-based dueling (no real leader sets)", "",
      "`n` = sets with a shadow copy per policy (spread evenly), `bits` = PSEL width, `B share` = accesses run with policy B.", "",
      "| A | B | n | bits | " + " | ".join(phases) + " | total | vs LRU | B share |",
      "|---|---|---:|---:|" + "---:|" * (len(phases) + 3)]
for a, b in PAIRS:
    Ta, Tb = table(a), table(b)
    for n in SHADOWS:
        sh = [m * (32 // n) for m in range(n)]
        for bits in BITS:
            m, share = R.sampled_duel(tr, Ta, Tb, sh, bits, pid, len(phases))
            res = dict(zip(phases, m.tolist()))
            L.append(row(a, b, n, bits, res)[:-1] + f" {100 * share:.0f}% |")
            tot = int(m.sum())
            if (a, b) not in best_s or tot < best_s[(a, b)][0]:
                best_s[(a, b)] = (tot, n, bits, res)

L += ["", "## Best sampler setting per pair", "",
      "| A | B | n | bits | " + " | ".join(phases) + " | total | vs LRU |",
      "|---|---|---:|---:|" + "---:|" * (len(phases) + 2)]
for (a, b), (tot, n, bits, res) in sorted(best_s.items(), key=lambda x: x[1][0]):
    L.append(row(a, b, n, bits, res))

L += ["", "## Best setting per pair", "",
      "| A | B | k | bits | " + " | ".join(phases) + " | total | vs LRU |",
      "|---|---|---:|---:|" + "---:|" * (len(phases) + 2)]
for (a, b), (tot, k, bits, res) in sorted(best.items(), key=lambda x: x[1][0]):
    L.append(row(a, b, k, bits, res))

if args.spec:
    traces = defaultdict(list)
    for p in sorted(args.spec.glob("*.csv")):
        traces[re.sub(r"-\d+B$", "", p.stem)].append(p)
    benches = sorted(traces)
    cols = {}
    for (a, b), (tot, k, bits, _) in best.items():
        cols[f"{a} vs {b} (k={k}, {bits}b)"] = ("duel", a, b, k, bits)
    for (a, b), (tot, n, bits, _) in best_s.items():
        cols[f"sampler {a} vs {b} (n={n}, {bits}b)"] = ("sampler", a, b, n, bits)
    for name in sorted({n for pr in PAIRS for n in pr} - {"lru"}):
        cols[name] = ("single", name)
    miss = defaultdict(lambda: defaultdict(int))
    for bch in benches:
        for p in traces[bch]:
            t = R.load_trace(p)
            miss[bch]["lru"] += R.simulate(t, "lru")
            for c, spec in cols.items():
                if spec[0] == "single":
                    miss[bch][c] += R.simulate(t, "table", table(spec[1]))
                elif spec[0] == "sampler":
                    sh = [m * (32 // spec[3]) for m in range(spec[3])]
                    miss[bch][c] += int(R.sampled_duel(t, table(spec[1]), table(spec[2]), sh, spec[4])[0].sum())
                else:
                    miss[bch][c] += R.duel(t, table(spec[1]), table(spec[2]), leader_sets(spec[3]), spec[4])
        print("spec", bch, flush=True)
    L += ["", "## Same policies on the DPC-3 L1D traces (miss change vs LRU, %)", "",
          "| policy | " + " | ".join(b.split(".")[1] for b in benches) + " | worst |",
          "|---|" + "---:|" * (len(benches) + 1)]
    for c in cols:
        v = [100 * (miss[bch][c] - miss[bch]["lru"]) / miss[bch]["lru"] for bch in benches]
        L.append(f"| {c} | " + " | ".join(f"{x:+.1f}" for x in v) + f" | {max(v):+.1f} |")

args.out.write_text("\n".join(L) + "\n")
print("\n".join(L[L.index("## Best sampler setting per pair"):]))
