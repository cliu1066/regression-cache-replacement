#!/usr/bin/env bash
# Download all traces (retrying failures) while running ChampSim + dataset build
# on each trace as soon as it is verified. Stops when every trace has decisions.
set -uo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
D="$(cd "$HERE/../.." && pwd)/data"
total=29
running() { pgrep -f "bash .*download_traces[.]sh" >/dev/null; }
running || { "$HERE/download_traces.sh" >> "$D/download.log" 2>&1 & }
while :; do
  JOBS=4 "$HERE/run_champsim.sh"
  n=$(ls "$D"/decisions/*.parquet 2>/dev/null | wc -l)
  echo "$(date +%T) decisions: $n/$total"
  (( n >= total )) && break
  if ! running; then
    # downloader finished; retry any trace that failed verification
    for f in "$D"/raw/*.champsimtrace.xz; do [[ -f "$f.ok" ]] || rm -f "$f"; done
    "$HERE/download_traces.sh" >> "$D/download.log" 2>&1 &
  fi
  sleep 60
done
