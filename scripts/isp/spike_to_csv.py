"""Convert a spike commit log of isp_bench into an L1D access trace.

  spike --log-commits isp_bench.riscv 2> isp_bench.commits
  python spike_to_csv.py isp_bench.commits isp_bench.csv

Every "mem 0xADDR" in the log is one data access (a store also prints the
value). Output columns match cache_logger plus a phase label:
  event_id,line_addr,pc,access_type,hit,phase
hit is -1 (spike has no cache). Phases are the windows between the paired
`csrr mcycle` reads that BENCH_BEGIN / BENCH_END execute (metrics.h), named in
order by --phases; accesses outside a window get an empty phase.
"""
import argparse
import re

ap = argparse.ArgumentParser()
ap.add_argument("log")
ap.add_argument("out")
ap.add_argument("--phases", default="gain,vfilter,downscale,bgmodel,detect")
ap.add_argument("--block", type=int, default=64)
args = ap.parse_args()
names = args.phases.split(",")
shift = args.block.bit_length() - 1

COMMIT = re.compile(r"^core\s+\d+:\s+\d+\s+0x([0-9a-f]+)\s+\(0x([0-9a-f]+)\)(.*)$")
MEM = re.compile(r"mem 0x([0-9a-f]+)( 0x[0-9a-f]+)?")


def is_csrr_mcycle(insn):
    # csrrs rd, mcycle(0xb00), x0  ==  csrr rd, mcycle
    return (insn & 0xFFF0707F) == 0xB0002073


reads = 0           # mcycle reads seen; odd count = inside a phase window
n = 0
with open(args.log, errors="replace") as src, open(args.out, "w") as out:
    out.write("event_id,line_addr,pc,access_type,hit,phase\n")
    for raw in src:
        m = COMMIT.match(raw)
        if not m:
            continue
        pc, insn, rest = int(m.group(1), 16), int(m.group(2), 16), m.group(3)
        if is_csrr_mcycle(insn):
            reads += 1
            continue
        phase = names[reads // 2] if reads % 2 == 1 and reads // 2 < len(names) else ""
        for a in MEM.finditer(rest):
            kind = "WRITE" if a.group(2) else "LOAD"
            out.write(f"{n},{int(a.group(1), 16) >> shift},{pc},{kind},-1,{phase}\n")
            n += 1
print(f"{n:,} accesses, {reads} mcycle reads ({reads // 2} phase windows) -> {args.out}")
if reads // 2 != len(names):
    print(f"warning: expected {len(names)} phase windows; check --phases")
