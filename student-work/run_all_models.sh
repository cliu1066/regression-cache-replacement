#!/usr/bin/env bash
# Re-run the five baseline and MCF frequency configs installed by apply.sh.
# Model entries live in an ARRAY, never in stdin. UART and make get /dev/null.
set -eo pipefail

cd /workspace/chipyard
source env.sh
cd /workspace/chipyard/sims/verilator

[[ -f /workspace/output/isp_bench.riscv ]] || {
  echo 'Missing benchmark: run make -C /workspace/course/benchmarks OUTDIR=/workspace/output' >&2
  exit 1
}

RUNS=(
  'Lru8WayConfig|Baseline - true LRU - 8-way'
  'ExactLru8WayConfig|Validation - exact-fill LRU - 8-way'
  'Random8WayConfig|Baseline - Random - 8-way'
  'LinRegMcfFrequencyInt8Config|MCF frequency-only model - int8 - 8-way'
  'LinRegMcfFrequencyFp32Config|MCF frequency-only model - fp32 - 8-way'
)

mkdir -p /workspace/student-work/results
OUT=$(mktemp -d /workspace/student-work/results/all-models-fixed-XXXXXX)
printf 'config,label,status,exit_code\n' > "$OUT/runs.csv"
printf 'RESULTS: %s\n' "$OUT"

FAILED=0
for ENTRY in "${RUNS[@]}"; do
  CONFIG=${ENTRY%%|*}
  LABEL=${ENTRY#*|}
  printf '\n========== %s ==========\nCONFIG: %s\n' "$LABEL" "$CONFIG" |
    tee "$OUT/$CONFIG.log" | tee -a "$OUT/all-models.log"
  printf 'CONFIG: %s\nLABEL: %s\n' "$CONFIG" "$LABEL" > "$OUT/$CONFIG.build.log"
  printf 'BUILDING %s\n' "$CONFIG"
  if make CONFIG="$CONFIG" -j4 < /dev/null >> "$OUT/$CONFIG.build.log" 2>&1; then
    if "./simulator-chipyard.harness-$CONFIG" /workspace/output/isp_bench.riscv < /dev/null 2>&1 |
      tee -a "$OUT/$CONFIG.log" | tee -a "$OUT/all-models.log"; then
      STATUS=completed
      EXIT_CODE=0
    else
      EXIT_CODE=$?
      STATUS=run_failed
      FAILED=1
    fi
  else
    EXIT_CODE=$?
    STATUS=build_failed
    FAILED=1
  fi
  printf 'STATUS: %s (exit %s)\n' "$STATUS" "$EXIT_CODE" |
    tee -a "$OUT/$CONFIG.log" | tee -a "$OUT/all-models.log"
  printf '"%s","%s","%s",%s\n' "$CONFIG" "$LABEL" "$STATUS" "$EXIT_CODE" >> "$OUT/runs.csv"
done

printf '\nFINISHED. Results saved in:\n%s\n' "$OUT"
exit "$FAILED"
