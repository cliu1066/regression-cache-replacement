# Vendored sources

Each directory is an unmodified copy of the files listed, at the pinned
revision. Changes needed for the bare-metal, FPU-less target live outside
these directories (see `../README.md`, "Changes to upstream code").

| Directory | Upstream | Revision | Files | Licence |
|---|---|---|---|---|
| `bzip2/` | https://gitlab.com/bzip2/bzip2 | tag `bzip2-1.0.8` (`6a8690fc8d26c815e798c588f796eabe9d684cf0`) | library sources (`blocksort.c bzlib.c compress.c crctable.c decompress.c huffman.c randtable.c`, headers) | BSD-style, `bzip2/LICENSE` |
| `lua/` | https://github.com/lua/lua | tag `v5.4.7` (`1ab3208a1fceb12fca8f24ba57d6e13c5bff15e3`) | all `l*.c`/`l*.h` except `lua.c`, `ltests.*` | MIT, end of `lua/lua.h` |
| `polybench/` | https://github.com/MatthiasJReisinger/PolyBenchC-4.2.1 | `3e872547cef7e5c9909422ef1e6af03cf4e56072` | `utilities/polybench.h`, `stencils/{jacobi-2d,heat-3d,fdtd-2d}` | Ohio State, `polybench/LICENSE.txt` |
| `olden/` | https://github.com/llvm/llvm-test-suite `MultiSource/Benchmarks/Olden` | `ab7aa81acb00cb8da5fb27c73bc6f50e2d42eb80` | `health/`, `mst/` (CMakeLists removed) | Olden licence, `olden/LICENSE.TXT` (no commercial redistribution) |
| `mibench-dijkstra/` | https://github.com/llvm/llvm-test-suite `MultiSource/Benchmarks/MiBench/network-dijkstra` | `ab7aa81acb00cb8da5fb27c73bc6f50e2d42eb80` | `dijkstra.c input.dat` + reference output | GPL (`mibench-dijkstra/LICENSE`) |
| `astar/` | https://github.com/justinhj/astar-algorithm-cpp | `c42fc81053e514eee11ae57a34da7171c80c2633` | `stlastar.h fsa.h` | MIT, `astar/license.txt` |
| `gapbs/` | https://github.com/sbeamer/gapbs | `941462c7c42e786e4e006a9211b0576ef78d23f7` | licence only; `../gapbs/bench_main.c` is a C port of `generator.h`, `builder.h`, `bfs.cc`, `sssp.cc` | BSD, `gapbs/LICENSE` |

The MiBench dijkstra source is GPL. That matters only if this repository is
ever distributed under a non-GPL licence; drop `dijkstra` from `WORKLOADS`
in the Makefile in that case (`gapbs` and `astar` cover the same ground).
