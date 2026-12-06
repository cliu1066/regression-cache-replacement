"""Compare the hardware sampler's view (+duel_trace=2) with the replay, access by access.

The shadow copies depend only on the stream of accesses to the sampled sets, so
the replay can reproduce them exactly from the spike trace. This lines up the
two streams and reports:
  - accesses the hardware saw that spike did not (or the reverse)
  - the first point where the two streams differ
  - shadow misses (A = LRU, B = model) and PSEL, per isp_bench phase, both sides

  # in the container (one config, about the same time as a normal run):
  ./simulator-chipyard.harness-DuelBranchInt8N1Config +duel_trace=2 /workspace/output/isp_bench.riscv \
      > /workspace/student-work/traces/duel_n1.trace
  # on the host:
  data/.venv/bin/python scripts/isp/check_duel_trace.py student-work/traces/duel_n1.trace --shadows 1
"""
import argparse
import difflib
import re
import sys
from pathlib import Path

import numpy as np
import pandas as pd

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "scripts/dpc3"))
import l1d_replay as R  # noqa: E402

ap = argparse.ArgumentParser()
ap.add_argument("hw_trace", type=Path)
ap.add_argument("--csv", type=Path, default=ROOT / "data/isp/isp_bench.csv")
ap.add_argument("--shadows", type=int, default=1)
ap.add_argument("--model", default="dpc3branch")
ap.add_argument("--psel-bits", type=int, default=3)
args = ap.parse_args()

# ---- hardware view
pat = re.compile(r"\[duel-access\] cycle=(\d+) set=(\d+) line=0x([0-9a-f]+) missA=(\d) missB=(\d) psel=(\d+)")
hw = [tuple(int(g, 16) if i == 2 else int(g) for i, g in enumerate(m.groups()))
      for m in map(pat.search, args.hw_trace.read_text(errors="replace").splitlines()) if m]
if not hw:
    sys.exit("no [duel-access] lines: was the simulator run with +duel_trace=2?")
switches = re.findall(r"\[duel\] cycle=(\d+) use_model=(\d) psel=(\d+)", args.hw_trace.read_text(errors="replace"))
print(f"hardware: {len(hw):,} sampled accesses, {len(switches)} policy switches")

# ---- replay view of the same sets
src = (ROOT / "student-work/patches/reg-replacement/RegWeights.scala").read_text()
W = {m.group(1): [(t, float(w)) for t, w in re.findall(r'"([\w ^]+)"\s*->\s*([-+0-9.eE]+)', m.group(2))]
     for m in re.finditer(r'RegModel\(\s*name\s*=\s*"(\w+)",\s*terms\s*=\s*Seq\((.*?)\),\s*evictHighest', src, re.S)}
TA, TB = R.LRU_TABLE, R.linear_table(W[args.model], int8=True)
df = pd.read_csv(args.csv, usecols=["line_addr", "phase"], keep_default_na=False)
line = df.line_addr.to_numpy().astype(np.int64)
phase = df.phase.to_numpy()
sampled = [k * (32 // args.shadows) for k in range(args.shadows)]
kof = {s: k for k, s in enumerate(sampled)}
pmax = (1 << args.psel_bits) - 1
psel = (pmax + 1) // 2
A, B = R._new_cache(args.shadows, 8), R._new_cache(args.shadows, 8)
rp, rphase = [], []
for i in np.flatnonzero(np.isin(line % 32, sampled)):
    k = kof[int(line[i] % 32)]
    ma = bool(R._cache_access(*A, k, line[i], TA, 8))
    mb = bool(R._cache_access(*B, k, line[i], TB, 8))
    rp.append((int(line[i]), int(ma), int(mb), psel))
    rphase.append(phase[i])
    if ma and not mb and psel < pmax:
        psel += 1
    elif mb and not ma and psel > 0:
        psel -= 1
print(f"replay:   {len(rp):,} sampled accesses")

# ---- align by line address
hl = [h[2] for h in hw]
rl = [r[0] for r in rp]
sm = difflib.SequenceMatcher(None, rl, hl, autojunk=False)
extra_hw = missing_hw = 0
first = None
for tag, i1, i2, j1, j2 in sm.get_opcodes():
    if tag == "equal":
        continue
    extra_hw += j2 - j1
    missing_hw += i2 - i1
    if first is None:
        first = (tag, i1, i2, j1, j2)
print(f"aligned: {sum(b.size for b in sm.get_matching_blocks()):,} common accesses, "
      f"{extra_hw:,} only in hardware, {missing_hw:,} only in replay")
if first:
    tag, i1, i2, j1, j2 = first
    print(f"first difference ({tag}) at replay access {i1} (phase '{rphase[i1] if i1 < len(rphase) else ''}'), "
          f"hardware access {j1} (cycle {hw[j1][0] if j1 < len(hw) else '-'})")
    print("  replay lines:  ", [hex(x) for x in rl[i1:min(i2, i1 + 6)]])
    print("  hardware lines:", [hex(x) for x in hl[j1:min(j2, j1 + 6)]])

# ---- per phase, using the replay's phase labels for matched accesses
rows = {}
for blk in sm.get_matching_blocks():
    for d in range(blk.size):
        i, j = blk.a + d, blk.b + d
        p = rphase[i] or "(outside)"
        r = rows.setdefault(p, dict(n=0, rA=0, rB=0, hA=0, hB=0, rpsel=[], hpsel=[], diff=0))
        r["n"] += 1
        r["rA"] += rp[i][1]; r["rB"] += rp[i][2]
        r["hA"] += hw[j][3]; r["hB"] += hw[j][4]
        r["rpsel"].append(rp[i][3]); r["hpsel"].append(hw[j][5])
        r["diff"] += (rp[i][1], rp[i][2]) != (hw[j][3], hw[j][4])
print("\n| phase | matched accesses | replay missA / missB | hw missA / missB | outcome differs | replay PSEL start->end | hw PSEL start->end |")
print("|---|---:|---:|---:|---:|---|---|")
for p, r in rows.items():
    print(f"| {p} | {r['n']:,} | {r['rA']} / {r['rB']} | {r['hA']} / {r['hB']} | {r['diff']} | "
          f"{r['rpsel'][0]}->{r['rpsel'][-1]} | {r['hpsel'][0]}->{r['hpsel'][-1]} |")
