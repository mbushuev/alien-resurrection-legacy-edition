"""Private NTSC-U paired motion checks. Same replay with opposite ray phases."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
from pathlib import Path

import numpy as np
from PIL import Image

from check_light_walk import capture, TORCH
from check_temporal_paths import lines, records


def routes():
    # Up and back across the deck, then a faster pan across the portal.
    yield "pitch", 8, ["--mouse", "+48:19:0:3", "--mouse", "+67:19:0:-3"]
    yield "yaw", 2, ["--mouse", "+48:19:6:1", "--mouse", "+67:19:-6:-1"]
    yield "rails", 0, ["--mouse", "+21:90:10:-1"]
    yield "walk", 4, ["--stick", "+34:70:128:0:128:128", "--mouse", "+52:25:3:0"]


def luminance(p):
    with Image.open(p) as im:
        assert im.size == (1280, 720)
        return np.asarray(im.convert("L"), np.float32)[86:606, 108:1172]


def compare(folder, name, ticks):
    a, b = [folder / (name + suffix) for suffix in ("A", "B")]
    first, second = lines(a), lines(b)
    for tag in ("game", "basis", "settle"):
        track = records(first, tag)
        assert track and track == records(second, tag), (name, tag)
    assert len(records(first, "settle")) >= len(ticks)
    previous = None
    for tick in ticks:
        x, y = [luminance(path / f"{tick}.png") for path in (a, b)]
        error = x - y
        avg = (x + y) * 0.5
        # The paired difference cancels true motion. Its temporal derivative
        # reveals unstable sampling even on bright, moving texture edges.
        if previous is not None:
            e = np.abs(error)
            change = np.abs(error - previous)
            contrast = np.abs(avg[:, 2:] - avg[:, :-2]).mean()
            yield (name, tick, e.mean(), np.sqrt(np.mean(e**2)), (e >= 4).sum(),
                   change.mean(), np.sqrt(np.mean(change**2)), contrast, avg.mean())
        previous = error


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", default="vulkan")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--routes", nargs="+", choices=[r[0] for r in routes()])
    parser.add_argument("--shadows-only", action="store_true", help="Offset direct visibility samples only, keeping GI and reflections identical")
    parser.add_argument("--after-turn", action="store_true",
                        help="Capture the end of each turn and the following stationary frames")
    args = parser.parse_args()
    args.scale = 3
    for key in ("exe", "cue", "states"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.out.mkdir()
    specs = []
    tests = []
    for name, slot, moves in routes():
        if args.routes and name not in args.routes:
            continue
        ticks = range(65, 113) if name == "rails" else range(34, 96)
        # Limit each invocation to the 64 slots in the native capture queue.
        if args.after_turn and name != "walk":
            ticks = range(78, 142) if name == "rails" else range(47, 111)
        tests.append((name, ticks))
        probe = "--test-shadow-phase" if args.shadows_only else "--test-pt-phase"
        for letter, phase in (("A", []), ("B", [probe])):
            opts = ["--path-tracing", *TORCH, *moves, *phase]
            specs.append((name + letter, slot, max(ticks) + 4, ticks, opts))
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        list(pool.map(lambda spec: capture(args, spec), specs))
    with (args.out / "motion.csv").open("x", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow("route tick mae rms pixels_ge4 change_mae change_rms contrast luma".split())
        for name, ticks in tests:
            rows = list(compare(args.out, name, ticks))
            writer.writerows(rows)
            moving = [row[2:] for row in rows if name == "rails" or 51 <= row[1] <= 86]
            if args.after_turn and name != "walk":
                # First interval starts after the last scripted turn. The
                # ladder route can still have residual camera motion.
                start = {"pitch": 89, "yaw": 92, "rails": 113}[name]
                for offset in (0, 8):
                    first = start + offset
                    tail = [row[2:] for row in rows if first <= row[1] < first + 8]
                    assert len(tail) == 8
                    print(name, first, np.mean(tail, axis=0).round(5))
            else:
                print(name, np.mean(moving, axis=0).round(5))


if __name__ == "__main__":
    main()
