"""Replay an isp_bench L1D trace through the hardware-exact 32 x 8 replay.

  python replay_isp.py isp_bench.csv [--hw-logs student-work/results]

Prints D$ misses per phase for LRU, Random, Belady and every model in
RegWeights.scala (int8 and fp32). The cache runs over the whole program, so each
phase starts with the state earlier code left; misses are counted only inside
each phase window. With --hw-logs, measured dc_miss from <Config>.log files
(apply.sh output) is shown next to the replay for configs it can match.
"""
import argparse
import re
import sys
from pathlib import Path

import numpy as np
import pandas as pd

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "dpc3"))
import l1d_replay as R  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("trace", type=Path)
ap.add_argument("--weights", type=Path,
                default=Path(__file__).resolve().parents[2] / "student-work/patches/reg-replacement/RegWeights.scala")
ap.add_argument("--hw-logs", type=Path, help="folder of apply.sh <Config>.log files")
ap.add_argument("--out", type=Path, help="also write the table as Markdown")
args = ap.parse_args()

df = pd.read_csv(args.trace, usecols=["line_addr", "phase"], dtype={"line_addr": np.uint64, "phase": str},
                 keep_default_na=False)
tr = R.trace_from_lines(df["line_addr"].to_numpy())
phases = [p for p in dict.fromkeys(df["phase"]) if p]
win = {p: (int(np.flatnonzero(df["phase"].to_numpy() == p)[0]),
           int(np.flatnonzero(df["phase"].to_numpy() == p)[-1]) + 1) for p in phases}

src = args.weights.read_text()
models = {m.group(1): [(t, float(w)) for t, w in re.findall(r'"([\w ^]+)"\s*->\s*([-+0-9.eE]+)', m.group(2))]
          for m in re.finditer(r'RegModel\(\s*name\s*=\s*"(\w+)",\s*terms\s*=\s*Seq\((.*?)\),\s*evictHighest', src, re.S)}

rows = []
for pol in ("lru", "random", "belady"):
    rows.append((pol, pol, None))
for n, terms in models.items():
    for q in ("int8", "fp32"):
        rows.append((f"{n}-{q}", "model", R.model_arrays(terms, int8=(q == "int8"))))


def config_name(key):
    special = {"lru": "Lru8WayConfig", "random": "Random8WayConfig"}
    if key in special:
        return special[key]
    if "-" not in key:
        return None
    n, q = key.rsplit("-", 1)
    camel = {"linregmixed": "LinRegMixed", "linregmcf": "LinRegMcf", "polymixed": "PolyMixed", "polymcf": "PolyMcf",
             "ranklin": "RankLin", "rankpoly": "RankPoly", "dpc3stream": "Dpc3Stream", "dpc3irreg": "Dpc3Irreg",
             "dpc3branch": "Dpc3Branch", "l1dstream": "L1dStream", "l1dirreg": "L1dIrreg", "l1dbranch": "L1dBranch"}
    return f"{camel.get(n, n)}{q.capitalize()}Config" if n in camel else None


def hw_misses(cfg):
    if not args.hw_logs or not cfg:
        return {}
    for f in args.hw_logs.rglob(f"{cfg}.log"):
        out = {}
        for line in f.read_text(errors="replace").splitlines():
            parts = line.split()
            if len(parts) == 11 and parts[0] in win and parts[-1].isdigit():
                out[parts[0]] = int(parts[-1])
        if out:
            return out
    return {}


head = "| policy | " + " | ".join(phases) + " | total | vs LRU |"
lines = [f"Replayed D$ misses per phase ({len(df):,} accesses). `replay (hw)` when a hardware log was found.", "",
         head, "|---|" + "---:|" * (len(phases) + 2)]
lru_total = None
for key, pol, arr in rows:
    per = {p: R.simulate(tr, pol, arr, count_from=a, count_to=b) for p, (a, b) in win.items()}
    tot = sum(per.values())
    lru_total = lru_total or tot
    hw = hw_misses(config_name(key))
    cells = [f"{per[p]}" + (f" ({hw[p]})" if p in hw else "") for p in phases]
    lines.append(f"| {key} | " + " | ".join(cells) + f" | {tot} | {100 * (tot - lru_total) / lru_total:+.1f}% |")
print("\n".join(lines))
if args.out:
    args.out.write_text("\n".join(lines) + "\n")
