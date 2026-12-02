#!/usr/bin/env bash
# Re-run the nine installed configs after the comparison wrappers were created.
# Model entries live in an ARRAY, never in stdin. UART and make get /dev/null.
set -eo pipefail

cd /workspace/chipyard
source env.sh
cd /workspace/chipyard/sims/verilator

[[ -f /workspace/output/isp_bench.riscv ]] || {
  echo 'Missing benchmark: run make -C /workspace/course/benchmarks OUTDIR=/workspace/output' >&2
  exit 1
}
[[ -f /workspace/chipyard/generators/chipyard/src/main/scala/config/AllModels8WayConfigs.scala ]] || {
  echo 'Comparison wrapper configs are missing. Use the same container as the previous batch.' >&2
  exit 1
}

RUNS=(
  'LinRegLru8WayConfig|Baseline - true LRU - 8-way'
  'LinRegExactLru8WayConfig|Validation - exact-fill LRU - 8-way'
  'LinRegRandom8WayConfig|Baseline - Random - 8-way'
  'BatchLinReg2Int8Config|Original two-feature model - int8 - 8-way'
  'BatchLinReg2Fp32Config|Original two-feature model - fp32 - 8-way'
  'BatchLinReg5Int8Config|Original five-feature model - int8 - 8-way'
  'BatchLinReg5Fp32Config|Original five-feature model - fp32 - 8-way'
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
