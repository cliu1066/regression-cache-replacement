# Replacement-policy workload suite: build, host reference, spike check.
# See README.md in this directory.
#
# Inside the course container, after `source env.sh`:
#     make -C /workspace/student-work/benchmarks            # RISC-V binaries
#     make -C /workspace/student-work/benchmarks host       # host reference builds
#     make -C /workspace/student-work/benchmarks check      # spike (no FPU) vs host
#
# Outputs:
#     $(OUTDIR)/<name>.riscv        one bare-metal binary per workload
#     $(OUTDIR)/host/<name>         native builds (reference checksums)
#     $(OUTDIR)/expected.csv        name,checksum from the host builds
#
# Problem sizes are make variables (see "Sizing" below), e.g.
#     make GAPBS_SCALE=13 MST_VERTICES=384
# The values used are baked into each binary and printed by it.

RISCV_PREFIX ?= riscv64-unknown-elf-
CC      := $(RISCV_PREFIX)gcc
CXX     := $(RISCV_PREFIX)g++
OBJDUMP := $(RISCV_PREFIX)objdump
HOSTCC  ?= gcc
HOSTCXX ?= g++
SPIKE   ?= spike

HERE   := $(abspath $(dir $(lastword $(MAKEFILE_LIST))))
TP     := $(HERE)/third_party
COURSE ?= /workspace/course/benchmarks
OUTDIR ?= /workspace/output/workloads
GEN    := $(OUTDIR)/gen

# Same target, specs and linker script as course/benchmarks/Makefile, so the
# binaries run exactly like isp_bench. There is no soft-float multilib in the
# toolchain, so code is compiled for rv64imafd/lp64d; no workload may execute
# an F/D instruction (BaselineConfig has no FPU), which `make check` verifies.
ARCH   ?= rv64imafd
ABI    ?= lp64d
CMODEL ?= medany
TGT_FLAGS := -march=$(ARCH) -mabi=$(ABI) -mcmodel=$(CMODEL) \
             -specs=htif_nano.specs -fno-builtin-printf
# htif.ld reserves only a 128 KiB heap and a 32 KiB stack (enough for
# isp_bench, which uses static arrays). Its PROVIDE()s yield to --defsym.
HEAP_SIZE  ?= 0x2000000
STACK_SIZE ?= 0x3F000
TGT_LDFLAGS := -static -T htif.ld -Wl,--defsym=__heap_size=$(HEAP_SIZE) \
               -Wl,--defsym=__stack_size_min=$(STACK_SIZE)
HOST_FLAGS  := -DWL_HOST

COMMON_FLAGS := -O2 -Wall -fno-common -I$(HERE)/common -I$(COURSE)

# ---------------------------------------------------------------- Sizing ----
BZIP2_BYTES      ?= 16384
DIJKSTRA_QUERIES ?= 3
HEALTH_LEVELS    ?= 5
HEALTH_STEPS     ?= 40
MST_VERTICES     ?= 256
GAPBS_SCALE      ?= 12
GAPBS_DEGREE     ?= 8
GAPBS_BFS_TRIALS ?= 4
GAPBS_SSSP_TRIALS ?= 2
LUA_NFUNCS       ?= 2
LUA_NSTMTS       ?= 6
LUA_FUEL         ?= 300
ASTAR_W          ?= 64
ASTAR_H          ?= 64
ASTAR_SEARCHES   ?= 4
PB_JACOBI_N      ?= 90
PB_JACOBI_TSTEPS ?= 10
PB_HEAT_N        ?= 24
PB_HEAT_TSTEPS   ?= 6
PB_FDTD_NX       ?= 64
PB_FDTD_NY       ?= 64
PB_FDTD_TMAX     ?= 10

WORKLOADS := bzip2 dijkstra health mst gapbs stencil lua astar

# ------------------------------------------------- per-workload settings ----
# <name>_SRCS: sources; <name>_FLAGS: extra flags; <name>_DEPS: extra
# prerequisites (inputs, patched sources).

BZIP2_INPUT := $(GEN)/bzip2-input-$(BZIP2_BYTES).txt
bzip2_SRCS  := $(HERE)/bzip2/bench_main.c \
               $(addprefix $(TP)/bzip2/,blocksort.c huffman.c crctable.c \
                 randtable.c compress.c decompress.c bzlib.c)
bzip2_FLAGS := -DBZ_NO_STDIO -I$(TP)/bzip2 -DBZIP2_INPUT='"$(BZIP2_INPUT)"'
bzip2_DEPS  := $(BZIP2_INPUT)

dijkstra_SRCS  := $(HERE)/dijkstra/bench_main.c
dijkstra_FLAGS := -I$(TP)/mibench-dijkstra \
                  -DDIJKSTRA_INPUT='"$(TP)/mibench-dijkstra/input.dat"' \
                  -DDIJKSTRA_QUERIES=$(DIJKSTRA_QUERIES) \
                  -Wno-return-type -Wno-unused-variable -Wno-unused-but-set-variable
dijkstra_DEPS  := $(TP)/mibench-dijkstra/input.dat

HEALTH_SRC  := $(GEN)/health
health_SRCS := $(HERE)/health/bench_main.c \
               $(HEALTH_SRC)/list.c $(HEALTH_SRC)/poisson.c $(HEALTH_SRC)/args.c
health_FLAGS := -I$(HEALTH_SRC) -DHEALTH_LEVELS=$(HEALTH_LEVELS) \
                -DHEALTH_STEPS=$(HEALTH_STEPS) -DTORONTO \
                -Wno-unused-variable -Wno-unused-but-set-variable
health_DEPS := $(HEALTH_SRC)/.patched

mst_SRCS  := $(HERE)/mst/bench_main.c \
             $(addprefix $(TP)/olden/mst/,hash.c makegraph.c args.c)
mst_FLAGS := -I$(TP)/olden/mst -DMST_VERTICES=$(MST_VERTICES) -DTORONTO \
             -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast \
             -Wno-unused-variable -Wno-unused-but-set-variable \
             -Wno-builtin-declaration-mismatch

GAPBS_GRAPH := $(GEN)/gapbs-s$(GAPBS_SCALE)-d$(GAPBS_DEGREE).graph
gapbs_SRCS  := $(HERE)/gapbs/bench_main.c
gapbs_FLAGS := -DGAPBS_SCALE=$(GAPBS_SCALE) -DGAPBS_DEGREE=$(GAPBS_DEGREE) \
               -DGAPBS_BFS_TRIALS=$(GAPBS_BFS_TRIALS) \
               -DGAPBS_SSSP_TRIALS=$(GAPBS_SSSP_TRIALS) \
               -DGAPBS_GRAPH='"$(GAPBS_GRAPH)"'
gapbs_DEPS  := $(GAPBS_GRAPH)

stencil_SRCS  := $(addprefix $(HERE)/stencil/,bench_main.c pb_jacobi_2d.c \
                   pb_heat_3d.c pb_fdtd_2d.c)
stencil_FLAGS := -I$(HERE)/stencil -I$(TP)/polybench/utilities \
                 $(addprefix -I$(TP)/polybench/stencils/,jacobi-2d heat-3d fdtd-2d) \
                 -DPB_JACOBI_N=$(PB_JACOBI_N) -DPB_JACOBI_TSTEPS=$(PB_JACOBI_TSTEPS) \
                 -DPB_HEAT_N=$(PB_HEAT_N) -DPB_HEAT_TSTEPS=$(PB_HEAT_TSTEPS) \
                 -DPB_FDTD_NX=$(PB_FDTD_NX) -DPB_FDTD_NY=$(PB_FDTD_NY) \
                 -DPB_FDTD_TMAX=$(PB_FDTD_TMAX) -Wno-unused-function

LUA_CORE := lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject \
            lopcodes lparser lstate lstring ltable ltm lundump lvm lzio \
            lauxlib lbaselib lcorolib lstrlib ltablib
lua_SRCS  := $(HERE)/lua/bench_main.c $(addprefix $(TP)/lua/,$(addsuffix .c,$(LUA_CORE)))
lua_FLAGS := -I$(TP)/lua -include $(HERE)/lua/lua_bare.h \
             -DLUA_SCRIPT='"$(HERE)/lua/minicc.lua"' \
             -DLUA_NFUNCS=$(LUA_NFUNCS) -DLUA_NSTMTS=$(LUA_NSTMTS) \
             -DLUA_FUEL=$(LUA_FUEL)
lua_DEPS  := $(HERE)/lua/minicc.lua $(HERE)/lua/lua_bare.h
lua_LIBS  := -lm
# Target only: a function using __builtin_setjmp (see lua_bare.h) saves every
# callee-saved register, including fs0-fs11, in its prologue. Making them
# fixed keeps that prologue free of FP stores.
lua_TGT_FLAGS := $(foreach r,0 1 2 3 4 5 6 7 8 9 10 11,-ffixed-fs$(r))

astar_SRCS  := $(HERE)/astar/bench_main.cpp
astar_FLAGS := -I$(TP)/astar -DASTAR_W=$(ASTAR_W) -DASTAR_H=$(ASTAR_H) \
               -DASTAR_SEARCHES=$(ASTAR_SEARCHES) \
               -std=gnu++17 -fno-exceptions -fno-rtti
astar_CXX   := 1

COMMON_SRCS := $(HERE)/common/bench.c
COMMON_DEPS := $(HERE)/common/bench.h $(COURSE)/metrics.h $(COURSE)/hpm.h \
               $(HERE)/Makefile

# ------------------------------------------------------------------ rules ----

TARGETS := $(addprefix $(OUTDIR)/,$(addsuffix .riscv,$(WORKLOADS)))
HOSTS   := $(addprefix $(OUTDIR)/host/,$(WORKLOADS))

.PHONY: all host check dump clean list
all: $(TARGETS)
host: $(HOSTS)
list:
	@echo $(WORKLOADS)

# Each workload depends on a stamp holding its full flag set, rewritten only
# when the flags change, so `make GAPBS_SCALE=13` rebuilds just that binary.
$(shell mkdir -p $(GEN))
define stamp_rules
$(1)_STAMP_TEXT := $$(TGT_FLAGS) $$(TGT_LDFLAGS) $$(COMMON_FLAGS) $$($(1)_FLAGS) $$($(1)_TGT_FLAGS) $$($(1)_LIBS)
ifneq ($$(file <$(GEN)/$(1).flags),$$($(1)_STAMP_TEXT))
$$(file >$(GEN)/$(1).flags,$$($(1)_STAMP_TEXT))
endif
$(1)_DEPS += $(GEN)/$(1).flags
endef
$(foreach w,$(WORKLOADS),$(eval $(call stamp_rules,$(w))))

# Single compile+link invocation per binary: htif_nano.specs must be read
# only once per gcc invocation (see course/benchmarks/Makefile). C++
# workloads compile their C helpers with -x c.
define workload_rules
$(OUTDIR)/$(1).riscv: $$($(1)_SRCS) $$($(1)_DEPS) $$(COMMON_SRCS) $$(COMMON_DEPS) | $(OUTDIR)
ifeq ($$($(1)_CXX),1)
	$$(CXX) $$(TGT_FLAGS) $$(COMMON_FLAGS) $$($(1)_FLAGS) $$($(1)_TGT_FLAGS) $$($(1)_SRCS) \
	    -x c $$(COMMON_SRCS) -x none -o $$@ $$(TGT_LDFLAGS) $$($(1)_LIBS)
else
	$$(CC) $$(TGT_FLAGS) $$(COMMON_FLAGS) $$($(1)_FLAGS) $$($(1)_TGT_FLAGS) $$($(1)_SRCS) \
	    $$(COMMON_SRCS) -o $$@ $$(TGT_LDFLAGS) $$($(1)_LIBS)
endif

$(OUTDIR)/host/$(1): $$($(1)_SRCS) $$($(1)_DEPS) $$(COMMON_SRCS) $$(COMMON_DEPS) | $(OUTDIR)/host
ifeq ($$($(1)_CXX),1)
	$$(HOSTCXX) $$(HOST_FLAGS) $$(COMMON_FLAGS) $$($(1)_FLAGS) $$($(1)_SRCS) \
	    -x c $$(COMMON_SRCS) -x none -o $$@ $$($(1)_LIBS)
else
	$$(HOSTCC) $$(HOST_FLAGS) $$(COMMON_FLAGS) $$($(1)_FLAGS) $$($(1)_SRCS) \
	    $$(COMMON_SRCS) -o $$@ $$($(1)_LIBS)
endif
endef
$(foreach w,$(WORKLOADS),$(eval $(call workload_rules,$(w))))

$(OUTDIR) $(OUTDIR)/host $(GEN):
	mkdir -p $@

# bzip2 input: the first BZIP2_BYTES bytes of the vendored Lua C sources
# (real, moderately compressible text), concatenated in sorted order.
$(BZIP2_INPUT): | $(GEN)
	LC_ALL=C cat $(sort $(wildcard $(TP)/lua/*.c)) | head -c $(BZIP2_BYTES) > $@
	@test $$(wc -c < $@) -eq $(BZIP2_BYTES) || { echo "input too short" >&2; rm -f $@; exit 1; }

# GAPBS graph, generated on the host (see gapbs/bench_main.c, GAPBS_GEN).
$(GAPBS_GRAPH): $(HERE)/gapbs/bench_main.c $(COMMON_SRCS) $(HERE)/common/bench.h | $(GEN)
	$(HOSTCC) -DWL_HOST -DGAPBS_GEN $(COMMON_FLAGS) \
	    -DGAPBS_SCALE=$(GAPBS_SCALE) -DGAPBS_DEGREE=$(GAPBS_DEGREE) \
	    $(HERE)/gapbs/bench_main.c $(COMMON_SRCS) -o $(GEN)/gapbs-gen-s$(GAPBS_SCALE)-d$(GAPBS_DEGREE)
	$(GEN)/gapbs-gen-s$(GAPBS_SCALE)-d$(GAPBS_DEGREE) $@

# Olden health with the no-FPU patch applied to a copy of the sources.
$(HEALTH_SRC)/.patched: $(wildcard $(TP)/olden/health/*) $(HERE)/health/olden-health-nofpu.patch | $(GEN)
	rm -rf $(HEALTH_SRC)
	mkdir -p $(HEALTH_SRC)
	cp $(TP)/olden/health/*.c $(TP)/olden/health/*.h $(HEALTH_SRC)/
	patch -s -p1 -d $(HEALTH_SRC) < $(HERE)/health/olden-health-nofpu.patch
	touch $@

dump: $(TARGETS)
	for t in $(TARGETS); do $(OBJDUMP) -d $$t > $${t%.riscv}.dump; done

# Run every RISC-V binary on spike WITHOUT F/D (an executed FP instruction
# traps, failing the run) and compare its checksum with the host build's.
# Also writes $(OUTDIR)/expected.csv for scripts/parse_results.py.
SPIKE_ISA ?= rv64imac_zicntr_zihpm
check: $(TARGETS) $(HOSTS)
	@printf 'workload,checksum\n' > $(OUTDIR)/expected.csv; \
	fail=0; \
	for w in $(WORKLOADS); do \
	  host=$$($(OUTDIR)/host/$$w | sed -n 's/^CHECKSUM,//p'); \
	  tgt=$$($(SPIKE) --isa=$(SPIKE_ISA) $(OUTDIR)/$$w.riscv 2>&1 | tee $(OUTDIR)/$$w.spike.log | sed -n 's/^CHECKSUM,//p'); \
	  printf '%s,%s\n' "$$w" "$$host" >> $(OUTDIR)/expected.csv; \
	  if [ -n "$$host" ] && [ "$$host" = "$$tgt" ]; then \
	    printf '  ok    %-10s %s\n' "$$w" "$$host"; \
	  else \
	    printf '  FAIL  %-10s host=%s spike=%s (see %s)\n' "$$w" "$$host" "$$tgt" "$(OUTDIR)/$$w.spike.log"; \
	    fail=1; \
	  fi; \
	done; \
	exit $$fail

clean:
	rm -rf $(OUTDIR)
