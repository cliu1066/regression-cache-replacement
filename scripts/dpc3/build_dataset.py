"""Turn a ChampSim LLC access log into eviction-decision training rows.

Replays the logged accesses through an idealized LRU cache. On every miss to a
full set it writes one row per resident candidate line with six features
computed from past events and a label from future events:
target = log2(1 + future_reuse) when the next use is within --horizon events.

Follows the handoff method (build_dataset.py) unchanged.
"""
import argparse
import csv
import math
from bisect import bisect_right
from collections import OrderedDict, defaultdict, deque
from pathlib import Path

import pyarrow as pa
import pyarrow.parquet as pq

parser = argparse.ArgumentParser()
parser.add_argument("input", type=Path)
parser.add_argument("output", type=Path)
parser.add_argument("--sets", type=int, default=2048)
parser.add_argument("--ways", type=int, default=8)
parser.add_argument("--horizon", type=int, default=10_000)
args = parser.parse_args()
if min(args.sets, args.ways, args.horizon) <= 0:
    parser.error("sets, ways, and horizon must be positive")

with args.input.open(newline="") as source:
    events = [
        (int(row["event_id"]), int(row["line_addr"]))
        for row in csv.DictReader(source)
    ]
if not events or any(a[0] >= b[0] for a, b in zip(events, events[1:])):
    raise SystemExit("Expected a nonempty CSV with increasing event IDs")

positions = defaultdict(list)
for index, (_, line) in enumerate(events):
    positions[line].append(index)

cache = [OrderedDict() for _ in range(args.sets)]
miss_history = [deque() for _ in range(args.sets)]
rows = []
decision_id = 0

schema = pa.schema([
    ("workload", pa.string()),
    *((name, pa.int64()) for name in (
        "decision_id", "event_id", "set_id", "way", "candidate_line",
        "recency", "frequency", "age", "lru_rank", "last_reuse",
        "set_pressure", "future_reuse"
    )),
    ("target", pa.float64()),
    ("oracle_victim", pa.bool_()),
    ("label_observed", pa.bool_()),
])

workload = args.input.name.removesuffix(".csv")

with pq.ParquetWriter(args.output, schema) as writer:
    for index, (event_id, line) in enumerate(events):
        set_id = line % args.sets
        resident = cache[set_id]
        recent_misses = miss_history[set_id]

        if line in resident:
            inserted, last, _ = resident.pop(line)
            resident[line] = (inserted, index, index - last)
            continue

        while recent_misses and recent_misses[0] < index - 1024:
            recent_misses.popleft()

        if len(resident) == args.ways:
            group = []
            for rank, (candidate, state) in enumerate(resident.items()):
                inserted, last, last_reuse = state
                uses = positions[candidate]
                next_index = bisect_right(uses, index)
                distance = (
                    uses[next_index] - index if next_index < len(uses) else None
                )
                observed = distance is not None and distance <= args.horizon
                frequency = next_index - bisect_right(uses, index - 1025)
                group.append(dict(
                    workload=workload,
                    decision_id=decision_id,
                    event_id=event_id,
                    set_id=set_id,
                    way=rank,
                    candidate_line=candidate,
                    recency=min(index - last, 255),
                    frequency=min(frequency, 15),
                    age=min(index - inserted, 255),
                    lru_rank=rank,
                    last_reuse=min(last_reuse, 255),
                    set_pressure=min(len(recent_misses), 15),
                    future_reuse=distance if observed else None,
                    target=math.log2(1 + distance) if observed else None,
                    oracle_victim=None,
                    label_observed=observed,
                ))

            if all(row["label_observed"] for row in group):
                farthest = max(row["future_reuse"] for row in group)
                for row in group:
                    row["oracle_victim"] = row["future_reuse"] == farthest

            rows.extend(group)
            decision_id += 1
            resident.popitem(last=False)

        recent_misses.append(index)
        resident[line] = (index, index, 0)

        if len(rows) >= 65_536:
            writer.write_table(pa.Table.from_pylist(rows, schema=schema))
            rows.clear()

    if rows:
        writer.write_table(pa.Table.from_pylist(rows, schema=schema))

print(f"{decision_id:,} decisions written to {args.output}")
