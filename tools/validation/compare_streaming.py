"""Compare complete private section runs, including startup and first view."""
import argparse
import csv
from pathlib import Path
import sys

from compare_perf import load


def compare(before, after, stop):
    a, b = [load(p / "run.log", 2, stop) for p in (before, after)]
    for tag in ("game", "actor", "arms", "av"):
        if a[tag] != b[tag]:
            raise ValueError(f"{after.name} different {tag}")
    old, new = a["perf"], b["perf"]
    consecutive = run = 0
    for row in new:
        run = run+1 if row[11] else 0
        consecutive = max(run, consecutive)
    u, v = [max(p, key=lambda row: row[6]) for p in (old, new)]
    return [after.name, stop, *(len(a[t]) for t in ("game", "actor", "arms", "av")),
            sum(r[6] for r in old), sum(r[6] for r in new), u[6], v[6], u[0], v[0],
            sum(r[7] for r in old), sum(r[7] for r in new), sum(r[11] > 0 for r in new),
            consecutive]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("pairs", type=Path, nargs="+", help="OLD NEW [OLD_EARLY NEW_EARLY ...]")
    args = parser.parse_args()
    if len(args.pairs) % 2:
        parser.error("Supply before/after directory pairs")
    output = csv.writer(sys.stdout, lineterminator="\n")
    output.writerow(["route", "stop_exclusive", "game_rows", "actor_rows", "arms_rows", "av_rows",
                     "old_total", "new_total", "old_peak", "new_peak", "old_peak_frame",
                     "new_peak_frame", "old_evictions", "new_evictions", "deferred_frames",
                     "max_consecutive_deferrals"])
    for before, after in zip(args.pairs[::2], args.pairs[1::2]):
        with (after / "summary.csv").open(newline="") as summary:
            runs = list(csv.DictReader(summary))
        if not runs or {r["run"] for r in runs} != {d.name for d in after.glob("L??S??") if d.is_dir()}:
            raise ValueError(f"{after} incomplete run")
        for r in sorted(runs, key=lambda r: r["run"]):
            output.writerow(compare(before / r["run"], after / r["run"], int(r["last"])+1))


if __name__ == "__main__":
    main()
