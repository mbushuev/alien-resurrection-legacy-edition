#!/usr/bin/env python3
"""Compare host pacing and rendering counts for the documented Deck routes."""
import math
from pathlib import Path
import re
import statistics
import sys


def measure(path):
    data = path.read_text(encoding="utf-8", errors="replace")
    finish = re.search(r"reached frame limit (\d+)", data)
    if not finish:
        raise ValueError(f"{path} did not finish")
    end = int(finish[1])
    if end == 3140:
        ranges = [("route", 2200, 3140), ("busy", 2400, 2700), ("near", 2740, 2800)]
    elif end in (12123, 14495):
        ranges = [("slot", end-420, end), ("forward", end-410, end-265),
                  ("back", end-255, end-120), ("turn", end-110, end-15)]
    else:
        raise ValueError(f"{path} unknown route")
    rows = {tag: {} for tag in ("pace", "host", "perf")}
    for tag, frame, values in re.findall(r"^\[I (pace|host|perf) *\] (\d+) (.+)$", data, re.M):
        rows[tag][int(frame)] = list(map(int, values.split()))
    for label, lo, hi in ranges:
        ticks = range(lo, hi)
        dt = [(rows["pace"][i][0] - rows["pace"][i-1][0]) / 1000 for i in ticks]
        if min(dt) <= 0:
            raise ValueError(f"{path} non-monotonic clock")
        cpu = [rows["host"][i][-1] / 1000 for i in ticks]
        draws = sum(rows["perf"][i][4] for i in ticks)
        p95 = sorted(dt)[math.ceil(len(dt)*.95)-1]
        print(f"{path.stem:12} {label:8} {len(dt):4} {1000/statistics.mean(dt):6.2f} "
              f"{p95:7.3f} {max(dt):7.3f} {sum(v>1000/60 for v in dt):5} "
              f"{sum(v>20 for v in dt):5} {statistics.mean(cpu):7.3f} {draws:8}")


if __name__ == "__main__":
    print("run          window      N    FPS  p95_ms  max_ms  >16.67   >20  cpu_ms    draws")
    for filename in sys.argv[1:]:
        measure(Path(filename))
