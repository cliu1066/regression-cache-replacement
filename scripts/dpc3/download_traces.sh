#!/usr/bin/env bash
# Download the DPC-3 SPEC traces used to train the Chipyard-test models
# (see ChampSim_Training_Trace_Handoff.md) into data/raw/ and verify them.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="$ROOT/data/raw"
BASE=https://dpc3.compas.cs.stonybrook.edu/champsim-traces/speccpu
mkdir -p "$OUT"

TRACES=(
  400.perlbench-41B 400.perlbench-50B
  403.gcc-16B 403.gcc-17B 403.gcc-48B
  410.bwaves-1963B 410.bwaves-2097B 410.bwaves-945B
  429.mcf-184B 429.mcf-192B 429.mcf-217B 429.mcf-22B 429.mcf-51B
  433.milc-127B 433.milc-274B 433.milc-337B
  445.gobmk-17B 445.gobmk-2B 445.gobmk-30B 445.gobmk-36B
  450.soplex-247B 450.soplex-92B
  459.GemsFDTD-1169B 459.GemsFDTD-1211B 459.GemsFDTD-1320B
  459.GemsFDTD-1418B 459.GemsFDTD-1491B 459.GemsFDTD-765B
  470.lbm-1274B
)

fetch() {
  f="$1.champsimtrace.xz"
  if [[ -f "$OUT/$f.ok" ]]; then echo "have $f"; return; fi
  echo "fetch $f"
  curl -sSfL --retry 5 -C - -o "$OUT/$f" "$BASE/$f"
  xz -t "$OUT/$f" && touch "$OUT/$f.ok" && echo "ok $f"
}
export -f fetch; export OUT BASE
# 4 parallel downloads; resumes partial files on rerun
printf '%s\n' "${TRACES[@]}" | xargs -P "${JOBS:-4}" -I{} bash -c 'fetch {}'
echo "all traces downloaded and verified"
