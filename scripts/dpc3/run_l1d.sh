#!/usr/bin/env bash
# Run every verified trace through bin/champsim_l1d (L1D 32 sets x 8 ways, LRU,
# cache_logger) with 1M warmup + 10M sim instructions.
#   data/l1d/events/<trace>.csv   every L1D access: event_id,line_addr,pc,access_type,hit
#   data/l1d/results/<trace>.txt  ChampSim statistics
set -euo pipefail
D="$(cd "$(dirname "$0")/../.." && pwd)/data"
mkdir -p "$D/l1d/events" "$D/l1d/results"
one() {
  name=$(basename "$1" .champsimtrace.xz)
  [[ -f "$D/l1d/results/$name.txt" ]] && grep -q "Simulation complete" "$D/l1d/results/$name.txt" && return
  CACHE_LOG_PATH="$D/l1d/events/$name.csv" "$D/ChampSim/bin/champsim_l1d" \
    --warmup-instructions 1000000 --simulation-instructions 10000000 \
    "$1" > "$D/l1d/results/$name.txt" 2>&1
  echo "done $name"
}
export -f one; export D
ls "$D"/raw/*.champsimtrace.xz | while read -r t; do if [[ -f "$t.ok" ]]; then echo "$t"; fi; done \
  | xargs -P "${JOBS:-6}" -I{} bash -c 'one {}'
