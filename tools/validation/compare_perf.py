"""Compare host costs and guest traces from two identical USA headless runs."""
import argparse
import csv
from math import ceil
from pathlib import Path
import statistics
import sys


def load(path, start, stop):
    tags = {k: [] for k in ("perf", "actor", "arms", "game", "av")}
    with path.open(encoding="utf-8", errors="replace") as log:
        for line in log:
            if not line.startswith("[I ") or line[8:10] != "] ":
                continue
            tag = line[3:8].rstrip()
            if tag in tags:
                row = tuple(map(int, line[10:].split()))
                if start <= row[0] < stop:
                    tags[tag].append(row)
    for tag in ("perf", "game", "av"):
        if [r[0] for r in tags[tag]] != list(range(start, stop)):
            raise ValueError(f"{path} missing or duplicate {tag} records")
    if any(r[3] != -1 for r in tags["av"]):
        raise ValueError("Use headless runs for exact trace comparison")
    return tags


def summary(label, data):
    p = data["perf"]
    cost = sorted(r[1] + r[2] for r in p)
    return [label, p[0][0], p[-1][0], len(p), round(statistics.mean(cost)),
            round(statistics.median(cost)), cost[ceil(.95 * len(cost)) - 1],
            max(cost), sum(x * 33868800 > 566107 * 1000000 for x in cost),
            sum(r[6] for r in p), sum(r[7] for r in p), max(r[8] for r in p)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    parser.add_argument("start", type=int)
    parser.add_argument("stop", type=int, help="first refresh to exclude")
    args = parser.parse_args()
    if args.start >= args.stop:
        parser.error("Choose a nonempty interval")
    a, b = [load(p, args.start, args.stop) for p in (args.before, args.after)]
    for tag in ("game", "actor", "arms", "av"):
        if a[tag] != b[tag]:
            raise ValueError(f"Different {tag} traces")
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["run", "first", "last", "count", "mean_us", "median_us", "p95_us",
                     "max_us", "over_budget", "uploads", "evictions", "peak_KiB"])
    writer.writerow(summary("before", a))
    writer.writerow(summary("after", b))


if __name__ == "__main__":
    main()
