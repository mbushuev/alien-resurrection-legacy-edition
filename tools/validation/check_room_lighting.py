"""Private USA room light regression. Output contains captures, use a fresh directory."""
import argparse
import csv
from pathlib import Path

import numpy as np

from check_frame_time import launch
from check_lighting import gray


FRAMES = {"1.1": (2499, 2543, 2599, 2635, 2901), "7.8": (2861, 2897, 2932, 2968, 3097)}
CONTROLS = {"main": [], "native": ["--no-room-relight"],
            "nospec": ["--no-light-specular"], "unmasked": ["--no-room-masks"]}


def capture(args, mode):
    case = argparse.Namespace(**vars(args))
    case.state = None
    case.modern = case.full_depth = True
    case.window = False
    case.out = args.out / mode
    level, section = map(int, args.route.split("."))
    dest = f"{section * 256 + level:x}:2"
    options = ["--trace-av", "--trace-lighting", "--frames", "3140", "--press", "865:cross:8",
               "--poke", "874:a4612:" + dest, "--poke", "874:96bbe:" + dest,
               "--press", "1920:cross:6", "--stick", "2300:1000:128:0:128:128", "--press", "2890:r2:6"]
    for f in FRAMES[args.route]:
        options += ["--shot", f"{f}:{f}.png"]
    log = launch(case, options + CONTROLS[mode])
    if mode == "main":
        cells = 455 if args.route == "1.1" else 219
        if not any(s.startswith("[I cells]") and int(s.split()[3]) == cells for s in log):
            raise ValueError("Expected USA level light cells")
        if not any(s.startswith("[I source]") for s in log):
            raise ValueError("Missing native light trace")


def measure(base, route):
    rows = []
    for frame in FRAMES[route]:
        lit = gray(base / "main", frame)
        for mode in ("native", "nospec", "unmasked"):
            diff = lit - gray(base / mode, frame)
            rows.append(dict(route=route, frame=frame, control=mode, mean=round(float(lit.mean()), 4),
                             mean_delta=round(float(diff.mean()), 5), max_lift=int(diff.max()),
                             max_reduction=int(-diff.min()), lifted_gt2=int((diff > 2).sum()),
                             reduced_gt2=int((diff < -2).sum()), near_white=int((lit >= 245).sum())))
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "textures", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("route", choices=FRAMES)
    args = parser.parse_args()
    for key in ("exe", "cue", "textures"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.out.mkdir()
    for mode in CONTROLS:
        capture(args, mode)
    rows = measure(args.out, args.route)
    with (args.out / "metrics.csv").open("x", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=rows[0], lineterminator="\n")
        writer.writeheader()
        writer.writerows(rows)
    spec = [r for r in rows if r["control"] == "nospec"]
    if args.route == "1.1" and not any(r["lifted_gt2"] > 5000 for r in spec):
        raise ValueError("Missing lamp reflection on 1.1")
    if any(r["max_lift"] > 50 for r in spec):
        raise ValueError("Unexpected specular spike")
    print(args.route, "largest specular lift", max(r["max_lift"] for r in spec))


if __name__ == "__main__":
    main()
