#!/usr/bin/env bash
# Clone and build two ChampSim binaries:
#   bin/champsim      llc_logger on the LLC (2048 sets x 8 ways, LRU)   - original method
#   bin/champsim_l1d  cache_logger on the L1D (32 sets x 8 ways, LRU)   - matches Rocket's D$
# Needs: build-essential git curl zip unzip tar pkg-config cmake ninja-build
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
CS="$ROOT/data/ChampSim"
[[ -d "$CS" ]] || git clone https://github.com/ChampSim/ChampSim.git "$CS"
cd "$CS"
git submodule update --init --recursive
[[ -x vcpkg/vcpkg ]] || ./vcpkg/bootstrap-vcpkg.sh -disableMetrics
./vcpkg/vcpkg install
# Report each tag lookup to the prefetcher hook once: stock ChampSim re-runs the hook
# every cycle a miss is retried (MSHR or lower queue full), duplicating log rows.
git apply --reverse --check "$HERE/champsim_once_per_access.patch" 2>/dev/null ||
  git apply "$HERE/champsim_once_per_access.patch"
for m in llc_logger cache_logger; do rm -rf "prefetcher/$m" && cp -r "$HERE/$m" "prefetcher/$m"; done
./config.sh "$HERE/llc_logger.json" && make -j"$(nproc)"
./config.sh "$HERE/l1d_logger.json" && make -j"$(nproc)"
mkdir -p "$ROOT/data/results"
git rev-parse HEAD > "$ROOT/data/results/champsim_commit.txt"
