#!/usr/bin/env python3
"""Summarise an apply.sh results directory.

Usage:
    python3 parse_results.py RESULTS_DIR [--baseline Lru8WayConfig]

Reads every <config>.log under RESULTS_DIR (flat single-program layout or the
<benchmark>/<config>.log multi-program layout), and writes:

    RESULTS_DIR/phases.csv    one row per benchmark x config x phase
    RESULTS_DIR/summary.csv   one row per benchmark x config: totals over the
                              measured phases, plus the change vs the baseline

It also checks that every config printed the same CHECKSUM for a benchmark
and, when RESULTS_DIR/expected.csv exists (copied from the workload suite's
`make check`), that it matches the host reference. A mismatch means the
hardware changed the program's result, so its numbers must not be used.

Only the Python standard library is used.
"""
import argparse
import csv
import os
import re
import sys

ROW_RE = re.compile(r"^(\S+)((?:\s+\d+)+)\s*$")


def parse_log(path):
    """Return dict with config, benchmark, status, checksum, columns, phases."""
    info = {"config": None, "benchmark": None, "status": None,
            "checksum": None, "columns": None, "phases": []}
    with open(path, errors="replace") as f:
        for line in f:
            line = line.rstrip("\n")
            if line.startswith("CONFIG: ") and info["config"] is None:
                info["config"] = line[len("CONFIG: "):].strip()
            elif line.startswith("BENCHMARK: ") and info["benchmark"] is None:
                b = os.path.basename(line[len("BENCHMARK: "):].strip())
                info["benchmark"] = b[:-len(".riscv")] if b.endswith(".riscv") else b
            elif line.startswith("STATUS: "):
                info["status"] = line[len("STATUS: "):].split()[0]
            elif line.startswith("CHECKSUM,"):
                info["checksum"] = line.split(",", 1)[1].strip()
            elif line.startswith("phase ") and "cycles" in line:
                info["columns"] = line.split()[1:]
            elif info["columns"]:
                m = ROW_RE.match(line)
                if m and len(m.group(2).split()) == len(info["columns"]):
                    vals = [int(v) for v in m.group(2).split()]
                    info["phases"].append((m.group(1), dict(zip(info["columns"], vals))))
    if info["status"] is None:
        # Older logs (before STATUS lines) count as completed if they finished.
        info["status"] = "completed" if info["checksum"] else "unknown"
    return info


def find_logs(root):
    for dirpath, _, files in os.walk(root):
        for name in sorted(files):
            if not name.endswith(".log"):
                continue
            if name.endswith(".build.log") or name == "all-models.log":
                continue
            yield os.path.join(dirpath, name)


def load_expected(root):
    path = os.path.join(root, "expected.csv")
    if not os.path.exists(path):
        return {}
    with open(path) as f:
        return {r["workload"]: r["checksum"] for r in csv.DictReader(f)}


def pct(new, old):
    return "" if not old else "%.2f" % (100.0 * (new - old) / old)


def main():
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("results_dir")
    ap.add_argument("--baseline", default="Lru8WayConfig")
    args = ap.parse_args()

    logs = [parse_log(p) for p in find_logs(args.results_dir)]
    logs = [l for l in logs if l["config"] and l["benchmark"]]
    if not logs:
        sys.exit("no simulator logs found under %s" % args.results_dir)

    expected = load_expected(args.results_dir)
    columns = []
    for l in logs:
        for c in l["columns"] or []:
            if c not in columns:
                columns.append(c)

    with open(os.path.join(args.results_dir, "phases.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["benchmark", "config", "phase"] + columns)
        for l in sorted(logs, key=lambda l: (l["benchmark"], l["config"])):
            for phase, vals in l["phases"]:
                w.writerow([l["benchmark"], l["config"], phase] +
                           [vals.get(c, "") for c in columns])

    # Totals over measured phases.
    totals = {}
    for l in logs:
        t = {c: sum(v.get(c, 0) for _, v in l["phases"]) for c in columns}
        totals[(l["benchmark"], l["config"])] = (l, t)

    problems = []
    by_bench = {}
    for (b, c), (l, t) in totals.items():
        by_bench.setdefault(b, []).append((c, l, t))

    with open(os.path.join(args.results_dir, "summary.csv"), "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["benchmark", "config", "status", "checksum_ok", "cycles",
                    "dc_miss", "instret", "cycles_vs_baseline_pct",
                    "dc_miss_vs_baseline_pct"])
        print("%-10s %-32s %-10s %12s %10s %9s %9s  %s" % (
            "benchmark", "config", "status", "cycles", "dc_miss",
            "cyc%", "miss%", "checksum"))
        for b in sorted(by_bench):
            rows = sorted(by_bench[b], key=lambda r: (r[0] != args.baseline, r[0]))
            base = next((t for c, l, t in rows if c == args.baseline and l["status"] == "completed"), None)
            sums = {l["checksum"] for c, l, t in rows if l["status"] == "completed" and l["checksum"]}
            ref = expected.get(b)
            if len(sums) > 1:
                problems.append("%s: configs disagree on CHECKSUM (%s)" % (b, ", ".join(sorted(sums))))
            for c, l, t in rows:
                ok = l["status"] == "completed" and l["checksum"] is not None
                if ok and ref is not None and l["checksum"] != ref:
                    ok = False
                    problems.append("%s/%s: CHECKSUM %s != host reference %s" % (b, c, l["checksum"], ref))
                if l["status"] != "completed":
                    problems.append("%s/%s: status %s" % (b, c, l["status"]))
                cyc, miss = t.get("cycles", 0), t.get("dc_miss", 0)
                dcyc = pct(cyc, base["cycles"]) if base and l["status"] == "completed" else ""
                dmiss = pct(miss, base.get("dc_miss", 0)) if base and l["status"] == "completed" else ""
                w.writerow([b, c, l["status"], "yes" if ok else "NO", cyc, miss,
                            t.get("instret", 0), dcyc, dmiss])
                print("%-10s %-32s %-10s %12d %10d %9s %9s  %s" % (
                    b, c, l["status"], cyc, miss, dcyc, dmiss, "ok" if ok else "BAD"))
            print()

    print("wrote %s and %s" % (os.path.join(args.results_dir, "phases.csv"),
                               os.path.join(args.results_dir, "summary.csv")))
    if problems:
        print("\nPROBLEMS:")
        for p in problems:
            print("  " + p)
        sys.exit(1)


if __name__ == "__main__":
    main()
