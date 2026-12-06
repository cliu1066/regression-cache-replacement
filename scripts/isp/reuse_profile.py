"""Per-set LRU stack-distance profiles: isp_bench L1 vs SPEC L1 vs SPEC LLC.

Stack distance of an access = number of distinct other lines touched in the same
set since this line was last touched. With 8 ways, LRU hits exactly when the
distance is < 8. Each stream is measured in its own cache geometry:
  isp_bench L1  data/isp/isp_bench.csv  (spike trace, 32 sets)
  SPEC L1       data/l1d/events/*.csv   (ChampSim L1D, 32 sets)
  SPEC LLC      data/events/*.csv       (ChampSim LLC, 2048 sets)
SPEC curves weight every benchmark equally (segments split their benchmark's weight).

  data/.venv/bin/python scripts/isp/reuse_profile.py [--max-rows 4000000]

Writes docs/figures/reuse_profile.png (+ .svg) and scripts/isp/reuse_profile.json.
"""
import argparse
import json
import re
from collections import defaultdict
from pathlib import Path

import numpy as np
import pandas as pd
from numba import njit

ROOT = Path(__file__).resolve().parents[2]
CAP = 256          # distances >= CAP share one bucket
WAYS = 8

ap = argparse.ArgumentParser()
ap.add_argument("--max-rows", type=int, default=4_000_000, help="accesses read per SPEC trace")
ap.add_argument("--out", type=Path, default=ROOT / "docs/figures/reuse_profile.png")
args = ap.parse_args()


@njit(cache=True)
def stack_hist(line, sets, cap):
    """hist[d] for d < cap, hist[cap] = d >= cap, hist[cap + 1] = first touch."""
    stack = np.full((sets, cap), -1, np.int64)
    depth = np.zeros(sets, np.int64)
    seen = dict()
    seen[np.int64(-1)] = True
    hist = np.zeros(cap + 2, np.int64)
    for i in range(len(line)):
        ln = line[i]
        s = ln % sets
        p = -1
        for j in range(depth[s]):
            if stack[s, j] == ln:
                p = j
                break
        if p >= 0:
            hist[p] += 1
        else:
            if ln in seen:
                hist[cap] += 1
            else:
                hist[cap + 1] += 1
                seen[ln] = True
            p = min(depth[s], cap - 1)
            if depth[s] < cap:
                depth[s] += 1
        for j in range(p, 0, -1):
            stack[s, j] = stack[s, j - 1]
        stack[s, 0] = ln
    return hist


def read_lines(path, nrows=None):
    return pd.read_csv(path, usecols=["line_addr"], dtype={"line_addr": np.int64},
                       nrows=nrows)["line_addr"].to_numpy()


def spec_profile(folder, sets):
    """Benchmark-balanced normalized histogram plus per-benchmark histograms."""
    traces = defaultdict(list)
    for p in sorted(folder.glob("*.csv")):
        traces[re.sub(r"-\d+B$", "", p.stem)].append(p)
    per_bench = {}
    for b, paths in traces.items():
        h = np.zeros(CAP + 2)
        for p in paths:
            x = stack_hist(read_lines(p, args.max_rows), sets, CAP)
            if x.sum():
                h += x / x.sum() / len(paths)
        if h.sum():
            per_bench[b] = h
        print(f"  {folder.name} {b}", flush=True)
    return np.mean(list(per_bench.values()), axis=0), per_bench


print("isp_bench")
isp = read_lines(ROOT / "data/isp/isp_bench.csv")
ph = pd.read_csv(ROOT / "data/isp/isp_bench.csv", usecols=["phase"], keep_default_na=False)["phase"].to_numpy()
h_isp = stack_hist(isp, 32, CAP).astype(float)
# bgmodel alone, measured inside the full stream so its stacks are warm
idx = np.flatnonzero(ph == "bgmodel")
full = stack_hist(isp[:idx[-1] + 1], 32, CAP) - stack_hist(isp[:idx[0]], 32, CAP)
h_bg = full.astype(float)
print("SPEC L1")
h_l1, l1_b = spec_profile(ROOT / "data/l1d/events", 32)
print("SPEC LLC")
h_llc, llc_b = spec_profile(ROOT / "data/events", 2048)


def summary(h):
    h = h / h.sum()
    reuse = h[:CAP + 1].sum()                     # exclude first touches
    return dict(lru_hit=float(h[:WAYS].sum() / reuse),
                band_8_15=float(h[WAYS:2 * WAYS].sum() / reuse),
                band_16_63=float(h[2 * WAYS:64].sum() / reuse),
                band_64_plus=float(h[64:CAP + 1].sum() / reuse),
                cold=float(h[CAP + 1]))


series = {"isp_bench L1 (all phases)": h_isp, "isp_bench L1, bgmodel phase": h_bg,
          "SPEC L1 (DPC-3, 32x8)": h_l1, "SPEC LLC (DPC-3, 2048x8)": h_llc}
res = {k: summary(v) for k, v in series.items()}
res["per_benchmark"] = {"SPEC L1": {b: summary(v) for b, v in l1_b.items()},
                        "SPEC LLC": {b: summary(v) for b, v in llc_b.items()}}
(ROOT / "scripts/isp/reuse_profile.json").write_text(json.dumps(res, indent=1))
for k in series:
    print(k, {a: round(v, 3) for a, v in res[k].items()})

# ------------------------------------------------------------------ figure
import matplotlib  # noqa: E402
matplotlib.use("Agg")
import matplotlib.pyplot as plt  # noqa: E402

INK, INK2, GRID = "#191919", "#666666", "#e6e6e6"
COL = {"isp_bench L1 (all phases)": "#257de0", "isp_bench L1, bgmodel phase": "#257de0",
       "SPEC L1 (DPC-3, 32x8)": "#f47230", "SPEC LLC (DPC-3, 2048x8)": "#00b894"}
STYLE = {"isp_bench L1, bgmodel phase": (0, (4, 2))}
plt.rcParams.update({"font.size": 10, "text.color": INK, "axes.labelcolor": INK2,
                     "xtick.color": INK2, "ytick.color": INK2, "axes.edgecolor": GRID})
fig, (ax1, ax2) = plt.subplots(1, 2, figsize=(12, 4.6), gridspec_kw=dict(width_ratios=[1.35, 1]))

# Left: CDF over reuses (first touches excluded)
x = np.arange(CAP + 1)
for k, h in series.items():
    r = h[:CAP + 1] / h[:CAP + 1].sum()
    ax1.step(x + 1, np.cumsum(r), where="post", color=COL[k], lw=2,
             ls=STYLE.get(k, "-"), label=k)
ax1.axvspan(WAYS + 1, 2 * WAYS + 1, color="#f2a600", alpha=0.12, lw=0)
ax1.axvline(WAYS + 1, color=INK2, lw=1)
ax1.text(WAYS + 0.8, 1.075, "LRU hits  |  8 ways", color=INK2, fontsize=8.5, ha="right", va="bottom")
ax1.text(np.sqrt((WAYS + 1) * (2 * WAYS + 1)), 1.075, "8-15", color=INK2, fontsize=8.5, ha="center", va="bottom")
ax1.set_xscale("log", base=2)
ax1.set_xticks([1, 2, 3, 5, 9, 17, 33, 65, 129, 257])
ax1.set_xticklabels(["0", "1", "2", "4", "8", "16", "32", "64", "128", "256+"])
ax1.set_xlim(1, 258); ax1.set_ylim(0, 1.06)
ax1.set_xlabel("per-set stack distance (distinct lines in the set since last use)")
ax1.set_ylabel("cumulative share of reuses")
ax1.set_title("Reuse distance, each stream in its own cache", loc="left", color=INK, fontsize=11, pad=20)
ax1.grid(True, color=GRID, lw=0.8); ax1.set_axisbelow(True)
ax1.legend(frameon=True, facecolor="white", edgecolor="none", framealpha=1, fontsize=8.5, loc="lower right")
for s in ("top", "right"):
    ax1.spines[s].set_visible(False)

# Right: what the LRU misses look like (reuse misses only), stacked bands
bands = [("band_8_15", "8-15: a thrash-resistant policy can keep these", "#f2a600"),
         ("band_16_63", "16-63", "#9c9c9c"), ("band_64_plus", "64+: no 8-way policy helps much", "#cfcfcf")]
names = ["isp_bench L1, bgmodel phase", "isp_bench L1 (all phases)", "SPEC L1 (DPC-3, 32x8)", "SPEC LLC (DPC-3, 2048x8)"]
labels = ["isp_bench\nbgmodel", "isp_bench\nall", "SPEC\nL1", "SPEC\nLLC"]
for i, k in enumerate(names):
    tot = 1 - res[k]["lru_hit"]
    left = 0.0
    for key, lab, c in bands:
        v = res[k][key] / tot if tot > 0 else 0
        ax2.barh(i, v, left=left, color=c, height=0.62, edgecolor="white", linewidth=2,
                 label=lab if i == 0 else None)
        if v > 0.05:
            ax2.text(left + v / 2, i, f"{100 * v:.0f}%", ha="center", va="center",
                     color=INK, fontsize=9)
        left += v
ax2.set_yticks(range(len(names))); ax2.set_yticklabels(labels)
ax2.invert_yaxis()
ax2.set_xlim(0, 1); ax2.set_xticks([0, .25, .5, .75, 1]); ax2.set_xticklabels(["0", "25%", "50%", "75%", "100%"])
ax2.set_xlabel("share of LRU reuse misses (stack distance >= 8)")
ax2.set_title("Where LRU's misses sit", loc="left", color=INK, fontsize=11, pad=20)
ax2.legend(frameon=False, fontsize=8.5, loc="upper center", bbox_to_anchor=(0.5, -0.17), ncol=1)
for s in ("top", "right", "left"):
    ax2.spines[s].set_visible(False)
ax2.tick_params(axis="y", length=0)

fig.tight_layout()
args.out.parent.mkdir(parents=True, exist_ok=True)
fig.savefig(args.out, dpi=160, bbox_inches="tight")
fig.savefig(args.out.with_suffix(".svg"), bbox_inches="tight")
print("wrote", args.out)
