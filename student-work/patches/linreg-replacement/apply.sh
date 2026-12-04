#!/usr/bin/env bash
# All commands for this policy live in the existing linreg patch directory.
# Plain `bash apply.sh` retains the original install behavior.
set -eo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
CY=/workspace/chipyard
RC="$CY/generators/rocket-chip"
UTIL_DIR="$RC/src/main/scala/util"
CONFIG_DIR="$CY/generators/chipyard/src/main/scala/config"

usage() {
  cat <<'HELP'
Usage:
  bash apply.sh                                Install the policy as before
  bash apply.sh --run-all [PROGRAM.riscv]       Run all 11 configs with labeled logs
  bash apply.sh --run-polynomial [PROGRAM.riscv] Run only the four polynomial approximations
  bash apply.sh --run-standardization [PROGRAM.riscv] LRU, Random vs linreg5raw (int8, fp32)
  bash apply.sh --build-benchmark SOURCE.c [OUTPUT.riscv]
  bash apply.sh --generated-dir DIRECTORY      Install an exported model registry

Default program: /workspace/output/isp_bench.riscv
Results: /workspace/student-work/results/linreg-<group>-<unique-id>/
HELP
}

load_environment() {
  cd "$CY"
  source env.sh
}

validate_sources() {
  local model_dir="$1"
  local file
  for file in LinRegWeights.scala LinRegConfigs.scala; do
    [[ -f "$model_dir/$file" ]] || { echo "Missing $model_dir/$file" >&2; return 1; }
  done
}

install_policy() {
  local model_dir="$1"
  local replacement="$UTIL_DIR/Replacement.scala"
  validate_sources "$model_dir"

  # Reuse the same exact-fill patch already supplied with the project.
  bash "$HERE/../dcache-exact-fill/apply.sh"
  cp "$HERE/LinRegReplacement.scala" "$model_dir/LinRegWeights.scala" "$UTIL_DIR/"

  if ! grep -q 'LinRegReplacement.fromString' "$replacement"; then
    sed -i '/def fromString/,/case t =>/{/case "lru" *=> new TrueLRU(n_ways)/a\    case r if r.startsWith("linreg") => LinRegReplacement.fromString(r, n_ways)
}' "$replacement"
    grep -q 'LinRegReplacement.fromString' "$replacement" || {
      echo "Could not register the linreg policy in $replacement" >&2
      return 1
    }
  fi

  # An older installer used a symlink. Remove the link before copying so the
  # mounted source file is never overwritten through the destination link.
  if [[ -L "$CONFIG_DIR/LinRegConfigs.scala" ]]; then
    rm -f "$CONFIG_DIR/LinRegConfigs.scala"
  fi
  cp "$model_dir/LinRegConfigs.scala" "$CONFIG_DIR/LinRegConfigs.scala"
  rm -f "$CY/.classpath_cache/chipyard.jar"
  echo '[linreg] installed the existing three Scala filenames; next build recompiles'
}

policy_is_installed() {
  cmp -s "$HERE/LinRegReplacement.scala" "$UTIL_DIR/LinRegReplacement.scala" &&
  cmp -s "$HERE/LinRegWeights.scala" "$UTIL_DIR/LinRegWeights.scala" &&
  cmp -s "$HERE/LinRegConfigs.scala" "$CONFIG_DIR/LinRegConfigs.scala" &&
  [[ -f "$UTIL_DIR/FillAwareReplacement.scala" ]] &&
  grep -q 'LinRegReplacement.fromString' "$UTIL_DIR/Replacement.scala"
}

build_benchmark() {
  local source="$1"
  [[ -f "$source" ]] || { echo "C source missing: $source" >&2; return 2; }
  source=$(realpath -- "$source")
  local output="${2:-$HERE/benchmarks/build/$(basename -- "${source%.c}").riscv}"
  mkdir -p -- "$(dirname -- "$output")"
  output=$(realpath -- "$output")
  load_environment

  # Same default ISA, ABI and HTIF linker settings as the course Makefile.
  riscv64-unknown-elf-gcc \
    -std=gnu99 -O2 -Wall -Wextra -fno-common -fno-builtin-printf \
    -march="${ARCH:-rv64imafd}" -mabi="${ABI:-lp64d}" -mcmodel=medany \
    -specs=htif_nano.specs -I/workspace/course/benchmarks \
    "$source" -o "$output" -static -T htif.ld
  printf 'Built benchmark: %s\n' "$output"
}

run_models() {
  local group="$1"
  local benchmark="${2:-/workspace/output/isp_bench.riscv}"
  validate_sources "$HERE"
  if [[ "$benchmark" != '/workspace/output/isp_bench.riscv' ]]; then
    [[ -f "$benchmark" && -r "$benchmark" && -s "$benchmark" ]] || {
      echo "Benchmark missing or unreadable: $benchmark" >&2
      return 2
    }
    benchmark=$(realpath -- "$benchmark")
  fi
  load_environment

  if [[ "$benchmark" == '/workspace/output/isp_bench.riscv' ]]; then
    make -C /workspace/course/benchmarks OUTDIR=/workspace/output < /dev/null
  fi
  if policy_is_installed; then
    echo '[linreg] policy already matches; reusing installed sources'
  else
    install_policy "$HERE"
  fi

  local -a runs=(
    'MixedPolyApproxInt8Config|APPROXIMATION - mixed polynomial - five printed terms - int8'
    'MixedPolyApproxFp32Config|APPROXIMATION - mixed polynomial - five printed terms - fp32'
    'McfPolyApproxInt8Config|APPROXIMATION - MCF polynomial - two printed terms - int8'
    'McfPolyApproxFp32Config|APPROXIMATION - MCF polynomial - two printed terms - fp32'
  )
  if [[ "$group" == standardization ]]; then
    runs=(
      'Lru8WayConfig|Baseline - true LRU - eight-way'
      'Random8WayConfig|Baseline - Random - eight-way'
      'LinReg5RawInt8EightWayConfig|Five-feature model, raw weights, evict highest - int8 - eight-way'
      'LinReg5RawFp32EightWayConfig|Five-feature model, raw weights, evict highest - fp32 - eight-way'
    )
  fi
  if [[ "$group" == all ]]; then
    runs=(
      'Lru8WayConfig|Baseline - true LRU - eight-way'
      'ExactLru8WayConfig|Validation - exact-fill LRU - eight-way'
      'Random8WayConfig|Baseline - Random - eight-way'
      'LinReg5RawInt8EightWayConfig|Five-feature model, raw weights, evict highest - int8 - eight-way'
      'LinReg5RawFp32EightWayConfig|Five-feature model, raw weights, evict highest - fp32 - eight-way'
      'LinRegMcfFrequencyInt8Config|MCF frequency-only model - int8 - eight-way'
      'LinRegMcfFrequencyFp32Config|MCF frequency-only model - fp32 - eight-way'
      "${runs[@]}"
    )
  fi

  # Catch mismatched config files before starting long builds.
  local entry config
  for entry in "${runs[@]}"; do
    config=${entry%%|*}
    if ! grep -Eq "^[[:space:]]*class[[:space:]]+$config[[:space:]]" "$HERE/LinRegConfigs.scala"; then
      echo "Missing $config in LinRegConfigs.scala. Copy the matched config file from this patch package." >&2
      return 1
    fi
  done

  mkdir -p /workspace/student-work/results
  local out
  out=$(mktemp -d "/workspace/student-work/results/linreg-$group-XXXXXX")
  printf 'RESULTS: %s\n' "$out"
  printf 'config,label,status,exit_code\n' > "$out/runs.csv"
  cp "$HERE/LinRegReplacement.scala" "$out/LinRegReplacement.scala.snapshot"
  cp "$HERE/LinRegWeights.scala" "$out/LinRegWeights.scala.snapshot"
  cp "$HERE/LinRegConfigs.scala" "$out/LinRegConfigs.scala.snapshot"
  cp "$HERE/apply.sh" "$out/apply.sh.snapshot"
  cp "$benchmark" "$out/benchmark.riscv"
  printf 'Original benchmark: %s\n' "$benchmark" > "$out/benchmark.txt"
  sha256sum "$out/benchmark.riscv" > "$out/benchmark.sha256"

  cd "$CY/sims/verilator"
  local label status exit_code
  local failed=0
  for entry in "${runs[@]}"; do
    config=${entry%%|*}
    label=${entry#*|}
    printf '\n========== %s ==========\nCONFIG: %s\nBENCHMARK: %s\n' "$label" "$config" "$benchmark" |
      tee "$out/$config.log" | tee -a "$out/all-models.log"
    printf 'CONFIG: %s\nLABEL: %s\n' "$config" "$label" > "$out/$config.build.log"
    printf 'BUILDING %s\n' "$config"
    if make CONFIG="$config" -j"${JOBS:-4}" < /dev/null >> "$out/$config.build.log" 2>&1; then
      if "./simulator-chipyard.harness-$config" "$out/benchmark.riscv" < /dev/null 2>&1 |
        tee -a "$out/$config.log" | tee -a "$out/all-models.log"; then
        status=completed
        exit_code=0
      else
        exit_code=$?
        status=run_failed
        failed=1
      fi
    else
      exit_code=$?
      status=build_failed
      failed=1
    fi
    printf 'STATUS: %s (exit %s)\n' "$status" "$exit_code" |
      tee -a "$out/$config.log" | tee -a "$out/all-models.log"
    printf '"%s","%s","%s",%s\n' "$config" "$label" "$status" "$exit_code" >> "$out/runs.csv"
  done
  printf '\nFINISHED. Results saved in:\n%s\n' "$out"
  return "$failed"
}

case "${1:-}" in
  '') install_policy "$HERE" ;;
  --help|-h) usage ;;
  --run-standardization)
    shift
    [[ $# -le 1 ]] || { usage >&2; exit 2; }
    run_models standardization "${1:-/workspace/output/isp_bench.riscv}"
    ;;
  --run-all|--run-polynomial)
    action="$1"
    shift
    [[ $# -le 1 ]] || { usage >&2; exit 2; }
    if [[ "$action" == --run-all ]]; then
      run_models all "${1:-/workspace/output/isp_bench.riscv}"
    else
      run_models polynomial "${1:-/workspace/output/isp_bench.riscv}"
    fi
    ;;
  --build-benchmark)
    shift
    [[ $# -ge 1 && $# -le 2 ]] || { usage >&2; exit 2; }
    build_benchmark "$@"
    ;;
  --generated-dir)
    [[ $# -eq 2 ]] || { usage >&2; exit 2; }
    install_policy "$(cd "$2" && pwd)"
    ;;
  *) usage >&2; exit 2 ;;
esac
