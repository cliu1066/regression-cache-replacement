#!/usr/bin/env bash
# All commands for this policy live in the reg-replacement patch directory.
# Plain `bash apply.sh` retains the original install behavior.
set -eo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CY=/workspace/chipyard
RC="$CY/generators/rocket-chip"
UTIL_DIR="$RC/src/main/scala/util"
CONFIG_DIR="$CY/generators/chipyard/src/main/scala/config"
ISP_BENCH=/workspace/output/isp_bench.riscv
SUITE_DIR=/workspace/student-work/benchmarks
SUITE_OUT=/workspace/output/workloads

usage() {
  cat <<'HELP'
Usage:
  bash apply.sh                              Install the policy
  bash apply.sh --run-all      [PROGRAMS]    Every config (baselines, exact LRU, linreg, poly)
  bash apply.sh --run-baseline [PROGRAMS]    LRU, Random (also used to size workloads)
  bash apply.sh --run-linreg   [PROGRAMS]    linregmixed, linregmcf (int8, fp32)
  bash apply.sh --run-poly     [PROGRAMS]    polymixed, polymcf (int8, fp32)

PROGRAMS is zero or more .riscv files, and/or --workloads, which means
isp_bench plus every binary of the workload suite in
/workspace/student-work/benchmarks (built first with its Makefile).
Default program: /workspace/output/isp_bench.riscv

Each config's simulator is built once and then runs every program.
Environment:
  JOBS=N          make -j for simulator builds (default 4)
  PARALLEL=N      programs simulated concurrently per config (default 1)
  SIM_TIMEOUT=D   kill a simulation after D (timeout(1) syntax, e.g. 4h)
  LOADMEM=0       load programs over TSI instead of preloading DRAM (slower)

Results: /workspace/student-work/results/reg-<group>-<unique-id>/
  one program:   <config>.log, runs.csv (same layout as before)
  several:       <benchmark>/<config>.log, runs.csv with a benchmark column
Summarise with: python3 /workspace/student-work/benchmarks/scripts/parse_results.py <dir>
HELP
}

load_environment() {
  cd "$CY"
  source env.sh
}

validate_sources() {
  local file
  for file in RegWeights.scala RegConfigs.scala; do
    [[ -f "$HERE/$file" ]] || { echo "Missing $HERE/$file" >&2; return 1; }
  done
}

install_policy() {
  local replacement="$UTIL_DIR/Replacement.scala"
  validate_sources

  # Reuse the same exact-fill patch already supplied with the project.
  bash "$HERE/../dcache-exact-fill/apply.sh"
  cp "$HERE/RegReplacement.scala" "$HERE/RegWeights.scala" "$UTIL_DIR/"

  # Remove files and dispatch lines left by an install from before the rename
  # (LinReg* names). Their duplicate config classes would break the build.
  rm -f "$UTIL_DIR/LinRegReplacement.scala" "$UTIL_DIR/LinRegWeights.scala" \
        "$CONFIG_DIR/LinRegConfigs.scala"
  sed -i '/LinRegReplacement\.fromString/d' "$replacement"

  # Route any "<model>-int8/-fp32" listed in RegWeights to RegReplacement.
  if ! grep -qw 'RegReplacement.handles' "$replacement"; then
    sed -i '/def fromString/,/case t =>/{/case "lru" *=> new TrueLRU(n_ways)/a\    case r if RegReplacement.handles(r) => RegReplacement.fromString(r, n_ways)
}' "$replacement"
    grep -qw 'RegReplacement.handles' "$replacement" || {
      echo "Could not register the reg policy in $replacement" >&2
      return 1
    }
  fi

  cp "$HERE/RegConfigs.scala" "$CONFIG_DIR/RegConfigs.scala"
  rm -f "$CY/.classpath_cache/chipyard.jar"
  echo '[reg] installed RegReplacement, RegWeights and RegConfigs; next build recompiles'
}

policy_is_installed() {
  cmp -s "$HERE/RegReplacement.scala" "$UTIL_DIR/RegReplacement.scala" &&
  cmp -s "$HERE/RegWeights.scala" "$UTIL_DIR/RegWeights.scala" &&
  cmp -s "$HERE/RegConfigs.scala" "$CONFIG_DIR/RegConfigs.scala" &&
  [[ -f "$UTIL_DIR/FillAwareReplacement.scala" ]] &&
  grep -qw 'RegReplacement.handles' "$UTIL_DIR/Replacement.scala" &&
  [[ ! -e "$UTIL_DIR/LinRegReplacement.scala" && ! -e "$CONFIG_DIR/LinRegConfigs.scala" ]]
}

# Benchmark name for a program path: file name without .riscv.
bench_name() {
  local b
  b=$(basename -- "$1")
  printf '%s\n' "${b%.riscv}"
}

# Run one simulation; writes <log> and <log>.status ("status exit_code").
run_one() {
  local config="$1" program="$2" log="$3" label="$4" benchmark="$5"
  local status exit_code
  local -a cmd=("./simulator-chipyard.harness-$config")
  # Preload the program into DRAM instead of writing it over the serial TSI
  # link: same measured results, minutes faster per run (LOADMEM=0 disables).
  if [[ "${LOADMEM:-1}" != 0 ]]; then
    cmd+=(+permissive "+loadmem=$program" +permissive-off)
  fi
  cmd+=("$program")
  if [[ -n "${SIM_TIMEOUT:-}" ]]; then
    cmd=(timeout "$SIM_TIMEOUT" "${cmd[@]}")
  fi
  printf '\n========== %s ==========\nCONFIG: %s\nBENCHMARK: %s\n' "$label" "$config" "$benchmark" > "$log"
  if "${cmd[@]}" < /dev/null >> "$log" 2>&1; then
    status=completed
    exit_code=0
  else
    exit_code=$?
    if [[ $exit_code -eq 124 && -n "${SIM_TIMEOUT:-}" ]]; then
      status=timeout
    else
      status=run_failed
    fi
  fi
  printf 'STATUS: %s (exit %s)\n' "$status" "$exit_code" >> "$log"
  printf '%s %s\n' "$status" "$exit_code" > "$log.status"
}

run_models() {
  local group="$1"
  shift
  local -a requested=("$@")
  local -a programs=()
  local p want_suite=0 want_isp=0
  validate_sources

  [[ ${#requested[@]} -gt 0 ]] || requested=("$ISP_BENCH")
  for p in "${requested[@]}"; do
    if [[ "$p" == --workloads ]]; then
      want_suite=1
      want_isp=1
    elif [[ "$p" == "$ISP_BENCH" ]]; then
      want_isp=1
    fi
  done

  load_environment

  if [[ $want_isp -eq 1 ]]; then
    make -C /workspace/course/benchmarks OUTDIR=/workspace/output < /dev/null
  fi
  if [[ $want_suite -eq 1 ]]; then
    make -C "$SUITE_DIR" OUTDIR="$SUITE_OUT" < /dev/null
  fi

  # Expand --workloads and resolve every program to an absolute path.
  for p in "${requested[@]}"; do
    if [[ "$p" == --workloads ]]; then
      programs+=("$ISP_BENCH")
      local w
      for w in $(make -s -C "$SUITE_DIR" list < /dev/null); do
        programs+=("$SUITE_OUT/$w.riscv")
      done
      continue
    fi
    [[ -f "$p" && -r "$p" && -s "$p" ]] || {
      echo "Benchmark missing or unreadable: $p" >&2
      return 2
    }
    programs+=("$(realpath -- "$p")")
  done
  # Drop duplicates (e.g. isp_bench named explicitly and via --workloads).
  local -a unique=()
  local -A seen=()
  for p in "${programs[@]}"; do
    [[ -n "${seen[$p]:-}" ]] && continue
    seen[$p]=1
    unique+=("$p")
  done
  programs=("${unique[@]}")
  local multi=0
  [[ ${#programs[@]} -gt 1 ]] && multi=1

  if policy_is_installed; then
    echo '[reg] policy already matches; reusing installed sources'
  else
    install_policy
  fi

  local -a baseline=(
    'Lru8WayConfig|Baseline - true LRU - eight-way'
    'Random8WayConfig|Baseline - Random - eight-way'
  )
  local -a linreg=(
    'LinRegMixedInt8Config|Linear, cross-workload, raw weights, evict highest - int8 - eight-way'
    'LinRegMixedFp32Config|Linear, cross-workload, raw weights, evict highest - fp32 - eight-way'
    'LinRegMcfInt8Config|Linear, mcf only, raw weights, evict highest - int8 - eight-way'
    'LinRegMcfFp32Config|Linear, mcf only, raw weights, evict highest - fp32 - eight-way'
  )
  local -a poly=(
    'PolyMixedInt8Config|Polynomial, cross-workload, raw weights, evict highest - int8 - eight-way'
    'PolyMixedFp32Config|Polynomial, cross-workload, raw weights, evict highest - fp32 - eight-way'
    'PolyMcfInt8Config|Polynomial, mcf only, raw weights, evict highest - int8 - eight-way'
    'PolyMcfFp32Config|Polynomial, mcf only, raw weights, evict highest - fp32 - eight-way'
  )
  local -a runs
  case "$group" in
    baseline) runs=("${baseline[@]}") ;;
    linreg)   runs=("${linreg[@]}") ;;
    poly)     runs=("${poly[@]}") ;;
    all)      runs=("${baseline[0]}"
                    'ExactLru8WayConfig|Validation - exact-fill LRU - eight-way'
                    "${baseline[@]:1}" "${linreg[@]}" "${poly[@]}") ;;
    *) echo "unknown group '$group'" >&2; return 2 ;;
  esac

  # Catch mismatched config files before starting long builds.
  local entry config
  for entry in "${runs[@]}"; do
    config=${entry%%|*}
    if ! grep -Eq "^[[:space:]]*class[[:space:]]+$config[[:space:]]" "$HERE/RegConfigs.scala"; then
      echo "Missing $config in RegConfigs.scala. Copy the matched config file from this patch package." >&2
      return 1
    fi
  done

  mkdir -p /workspace/student-work/results
  local out
  out=$(mktemp -d "/workspace/student-work/results/reg-$group-XXXXXX")
  printf 'RESULTS: %s\n' "$out"
  if [[ $multi -eq 1 ]]; then
    printf 'config,label,benchmark,status,exit_code\n' > "$out/runs.csv"
  else
    printf 'config,label,status,exit_code\n' > "$out/runs.csv"
  fi
  cp "$HERE/RegReplacement.scala" "$out/RegReplacement.scala.snapshot"
  cp "$HERE/RegWeights.scala" "$out/RegWeights.scala.snapshot"
  cp "$HERE/RegConfigs.scala" "$out/RegConfigs.scala.snapshot"
  cp "$HERE/apply.sh" "$out/apply.sh.snapshot"

  # Snapshot every program (and its sha256) so results stay reproducible.
  local -a snap=() bdirs=() bnames=()
  local bname bdir
  for p in "${programs[@]}"; do
    bname=$(bench_name "$p")
    if [[ $multi -eq 1 ]]; then
      bdir="$out/$bname"
      mkdir -p "$bdir"
    else
      bdir="$out"
    fi
    cp "$p" "$bdir/benchmark.riscv"
    printf 'Original benchmark: %s\n' "$p" > "$bdir/benchmark.txt"
    (cd "$bdir" && sha256sum benchmark.riscv > benchmark.sha256)
    snap+=("$bdir/benchmark.riscv")
    bdirs+=("$bdir")
    bnames+=("$bname")
  done
  if [[ $multi -eq 1 && -f "$SUITE_OUT/expected.csv" ]]; then
    cp "$SUITE_OUT/expected.csv" "$out/expected.csv"
  fi

  cd "$CY/sims/verilator"
  local label status exit_code i log
  local failed=0
  local parallel="${PARALLEL:-1}"
  # 1. Build every simulator first (sequentially: builds share the sbt
  #    project). A config whose build fails gets build_failed logs.
  local -A build_rc=()
  for entry in "${runs[@]}"; do
    config=${entry%%|*}
    label=${entry#*|}
    printf 'CONFIG: %s\nLABEL: %s\n' "$config" "$label" > "$out/$config.build.log"
    printf 'BUILDING %s\n' "$config"
    if make CONFIG="$config" -j"${JOBS:-4}" < /dev/null >> "$out/$config.build.log" 2>&1; then
      build_rc[$config]=0
    else
      build_rc[$config]=$?
    fi
  done

  # 2. Simulate every (config, program) pair from one pool of PARALLEL jobs,
  #    so a slow program on one config does not idle the other cores.
  for entry in "${runs[@]}"; do
    config=${entry%%|*}
    label=${entry#*|}
    [[ "${build_rc[$config]}" -eq 0 ]] || continue
    for i in "${!programs[@]}"; do
      log="${bdirs[$i]}/$config.log"
      printf 'RUNNING %s on %s\n' "${bnames[$i]}" "$config"
      if [[ "$parallel" -le 1 ]]; then
        run_one "$config" "${snap[$i]}" "$log" "$label" "${programs[$i]}"
      else
        while [[ $(jobs -rp | wc -l) -ge "$parallel" ]]; do
          wait -n || true
        done
        run_one "$config" "${snap[$i]}" "$log" "$label" "${programs[$i]}" &
      fi
    done
  done
  wait || true

  # 3. Collect results in config and program order, so logs read the same
  #    at any PARALLEL.
  for entry in "${runs[@]}"; do
    config=${entry%%|*}
    label=${entry#*|}
    if [[ "${build_rc[$config]}" -ne 0 ]]; then
      exit_code=${build_rc[$config]}
      failed=1
      for i in "${!programs[@]}"; do
        log="${bdirs[$i]}/$config.log"
        printf '\n========== %s ==========\nCONFIG: %s\nBENCHMARK: %s\nSTATUS: build_failed (exit %s)\n' \
          "$label" "$config" "${programs[$i]}" "$exit_code" | tee "$log" | tee -a "$out/all-models.log"
        if [[ $multi -eq 1 ]]; then
          printf '"%s","%s","%s","%s",%s\n' "$config" "$label" "${bnames[$i]}" build_failed "$exit_code" >> "$out/runs.csv"
        else
          printf '"%s","%s","%s",%s\n' "$config" "$label" build_failed "$exit_code" >> "$out/runs.csv"
        fi
      done
      continue
    fi
    for i in "${!programs[@]}"; do
      log="${bdirs[$i]}/$config.log"
      read -r status exit_code < "$log.status"
      rm -f "$log.status"
      [[ "$status" == completed ]] || failed=1
      cat "$log" | tee -a "$out/all-models.log"
      if [[ $multi -eq 1 ]]; then
        printf '"%s","%s","%s","%s",%s\n' "$config" "$label" "${bnames[$i]}" "$status" "$exit_code" >> "$out/runs.csv"
      else
        printf '"%s","%s","%s",%s\n' "$config" "$label" "$status" "$exit_code" >> "$out/runs.csv"
      fi
    done
  done
  printf '\nFINISHED. Results saved in:\n%s\n' "$out"
  return "$failed"
}

case "${1:-}" in
  '') install_policy ;;
  --help|-h) usage ;;
  --run-all|--run-baseline|--run-linreg|--run-poly)
    group=${1#--run-}
    shift
    run_models "$group" "$@"
    ;;
  *) usage >&2; exit 2 ;;
esac
