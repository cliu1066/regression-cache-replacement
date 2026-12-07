#!/usr/bin/env bash
# Run every trace in data/raw/ through ChampSim (1M warmup, 10M sim instructions),
# then convert its LLC access log to eviction-decision Parquet.
#   data/events/<trace>.csv, data/results/<trace>.txt, data/decisions/<trace>.parquet
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
D="$ROOT/data"
PY="${PY:-$D/.venv/bin/python}"
mkdir -p "$D/events" "$D/results" "$D/decisions"

one() {
  # bash -c does not inherit the script's set -e, so stop on errors here too.
  set -euo pipefail
  trace="$1"; name=$(basename "$trace" .champsimtrace.xz)
  if [[ ! -f "$D/decisions/$name.parquet" ]]; then
    LLC_LOG_PATH="$D/events/$name.csv" "$D/ChampSim/bin/champsim" \
      --warmup-instructions 1000000 --simulation-instructions 10000000 \
      "$trace" > "$D/results/$name.txt" 2>&1
    # A killed or crashed run must not become a partial decisions file that
    # later reruns would skip (run_l1d.sh uses the same completion check).
    grep -q "Simulation complete" "$D/results/$name.txt" ||
      { echo "ChampSim did not finish $name; see $D/results/$name.txt" >&2; return 1; }
    "$PY" -I "$HERE/build_dataset.py" "$D/events/$name.csv" "$D/decisions/$name.parquet.tmp"
    mv "$D/decisions/$name.parquet.tmp" "$D/decisions/$name.parquet"
  fi
}
export -f one; export D HERE PY
ls "$D"/raw/*.champsimtrace.xz | while read -r t; do if [[ -f "$t.ok" ]]; then echo "$t"; fi; done \
  | xargs -P "${JOBS:-4}" -I{} bash -c 'one {}'
