"""Reproduce the USA Legacy texture workload in private per-section folders."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
from pathlib import Path
import subprocess
import time

from compare_perf import load, summary


# SLUS-00633 PACK.BIN entries with a RAT (room/actor) chunk.
# Section zero holds shared data. Trailing empty WADs are not playable.
SECTIONS = {1: 4, 2: 5, 3: 5, 5: 10, 6: 10, 7: 9, 8: 6, 9: 11, 11: 9, 12: 6}


def run(args, route):
    level, section = map(int, route.split("."))
    if not 1 <= section <= SECTIONS.get(level, 0):
        raise ValueError(route)
    name = f"L{level:02}S{section:02}"
    work = args.out / name
    work.mkdir()
    dest = f"{section*256+level:x}:2"
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", "legacy",
           "--skip-intro", "--trace-actors", "--trace-av", "--trace-perf", "--frames", str(args.stop),
           "--press", "865:cross:8", "--poke", "874:a4612:"+dest, "--poke", "874:96bbe:"+dest,
           "--press", "1920:cross:6", "--stick", "2300:1000:128:0:128:128", "--press", "2890:r2:6",
           "--press", "3230:r2:6", "--aspect", "16:9", "--renderer", "hw", "--gpu-driver", "vulkan",
           "--scale", "5", "--msaa", "4", "--texture-cache", "--texture-filter", "mmpx4",
           "--mipmaps", "--anisotropy", "16", "--scaler", "lanczos", "--fmv-scaler", "lanczos",
           "--hd-textures", "--pgxp-cpu", "--pgxp-cull", "--true-color", "--textures", args.textures]
    start = 1600 if args.early else 2200
    if args.early:
        cmd[cmd.index("--stick")+1] = "1610:620:128:0:128:128"
        cmd += ["--stick", "1700:75:190:0:214:128"]
    path = work / "run.log"
    with path.open("xb") as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, timeout=215, check=True,
                       creationflags=getattr(subprocess, 'BELOW_NORMAL_PRIORITY_CLASS', 0))
    data = load(path, start, args.stop)
    if args.reference:
        old = load(args.reference / name / "run.log", start, args.stop)
        for tag in ("game", "actor", "arms", "av"):
            if data[tag] != old[tag]:
                raise ValueError(f"{name} different {tag}")
    g, p = data["game"], data["perf"]
    active = sum(r[6:8] == (level, section) and r[1] < 32 for r in g)
    if not active:
        raise ValueError(f"{name} did not reach gameplay")
    return summary(name, data) + [active, len(data["actor"]), max(r[6] for r in p),
                                  max(r[7] for r in p), sum(r[7] >= 100 for r in p),
                                  sum(len(r) > 11 and r[11] > 0 for r in p),
                                  len({r[11:14] for r in g})]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "textures", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("routes", nargs="+", help="all or level.section e.g. 7.9 8.4")
    parser.add_argument("--early", action="store_true", help="move before attacks at the section entrance")
    parser.add_argument("--stop", type=int, default=3230)
    parser.add_argument("--reference", type=Path)
    parser.add_argument("--jobs", type=int, default=1, choices=range(1, 5))
    args = parser.parse_args()
    for key in ("exe", "cue", "textures"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    if args.routes == ["all"]:
        args.routes = [f"{lv}.{s}" for lv, count in SECTIONS.items() for s in range(1, count+1)]
    start = 1600 if args.early else 2200
    if args.stop <= start or len(set(args.routes)) != len(args.routes):
        parser.error(f"Choose distinct sections and a stop after {start}")
    args.out.mkdir()

    def checked(route):
        if (args.out / "STOP").exists():
            return None
        start = time.monotonic()
        try:
            row = run(args, route)
        except (OSError, ValueError, subprocess.SubprocessError) as error:
            print(route, str(error), flush=True)
            return None
        print(round(time.monotonic()-start, 1), *row, flush=True)
        return row

    failures = 0
    with ThreadPoolExecutor(max_workers=args.jobs) as pool, (args.out / "summary.csv").open("x", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(["run", "first", "last", "count", "mean_us", "median_us", "p95_us",
                         "max_us", "over_budget", "uploads", "evictions", "peak_KiB", "active",
                         "actor_rows", "max_uploads", "max_evictions", "heavy_eviction_frames",
                         "deferred_frames", "positions"])
        for row in pool.map(checked, args.routes):
            if row is None:
                failures += 1
                continue
            writer.writerow(row)
            out.flush()
    if failures:
        raise SystemExit(f"{failures} missing or failed routes")


if __name__ == "__main__":
    main()
