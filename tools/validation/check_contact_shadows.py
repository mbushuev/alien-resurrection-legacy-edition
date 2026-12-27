"""Private USA regressions. Use copied states and a fresh output directory."""
import argparse
import csv
from pathlib import Path
import struct

import cv2
import numpy as np

from check_frame_time import launch

STILL = range(6, 34)
TURN = (14, 26, 34, 49, 66, 100, 126)


def capture(args, name, offsets, options):
    case = argparse.Namespace(**vars(args))
    case.modern = case.full_depth = True
    case.window = False
    case.out = args.out / name
    start = args.start
    cmds = ["--trace-av", "--trace-lighting", "--load-state", f"800:{case.state}",
            "--frames", str(start + max(offsets) + 9)]
    for k in offsets:
        cmds.extend(["--shot", f"{start+k}:{k}.png"])
    launch(case, cmds + options)


def gray(base, name, k):
    image = cv2.imread(str(base / name / f"{k}.png"), cv2.IMREAD_GRAYSCALE)
    if image is None or image.shape != (1200, 2133):
        raise ValueError(f"Bad capture {name} +{k}")
    return image.astype(np.int16)


def pair(args, writer, name, offsets, opts):
    capture(args, name, offsets, opts)
    capture(args, name+"off", offsets, opts + ["--no-flashlight-shadows"])
    previous = None
    areas, deltas = [], []
    for k in offsets:
        a = gray(args.out, name, k)
        shade = gray(args.out, name+"off", k) - a
        area = int((shade > 8).sum())
        change = int((abs(shade - previous) > 8).sum()) if previous is not None else None
        writer.writerow((name, k, round(float(a.mean()), 4), area, change))
        previous = shade
        areas.append(area)
        if change is not None:
            deltas.append(change)
    print(name, min(areas), max(areas), "adjacent change", np.median(deltas), max(deltas))
    if args.baseline:
        return
    if name == "turn":
        if min(areas) < 1000 or deltas[-1] > 100:
            raise ValueError("Missing or unstable ladder shadow after settling")
    elif min(areas) < 100000 or max(areas) > 200000 or max(deltas) > 1500:
        raise ValueError("Shadow dropout on the 9322 stationary view")


def distance_probe(args, writer):
    """Run only on a separate validation build with ladder_distance.patch."""
    from os import environ
    if args.start != 19799:
        raise ValueError("The projection probe requires 19799")
    poses = range(13, 64)
    old = environ.get("ARLE_PROBE_Z")
    try:
        for delta, low, high, jump in [(1220, 14500, 17500, 500),
                                       (2688, 5100, 6300, 300),
                                       (5830, 1100, 2250, 650)]:
            environ["ARLE_PROBE_Z"] = str(delta)
            name = f"z{delta}"
            capture(args, name, poses, ["--mouse", "19815:18:4:0", "--mouse", "19833:34:-4:0"])
            counts = []
            for k in poses:
                image = cv2.imread(str(args.out / name / f"{k}.png"))
                b, g, r = cv2.split(image[230:785, 525:1450].astype(np.int16))
                pixels = int(((r > 45) & (r > 1.3*g) & (4*b < r)).sum())
                writer.writerow((name, k, pixels))
                counts.append(pixels)
            peak = int(np.max(np.abs(np.diff(counts))))
            print(name, min(counts), max(counts), peak)
            if not args.baseline and (min(counts) < low or max(counts) > high or peak > jump):
                raise ValueError("Lost marking, unexpected view or missing projection probe")
    finally:
        if old is None:
            environ.pop("ARLE_PROBE_Z", None)
        else:
            environ["ARLE_PROBE_Z"] = old


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "textures", "out", "state"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--baseline", action="store_true", help="Report old renderers without thresholds")
    parser.add_argument("--distance-probe", action="store_true", help="Requires the test-only projection patch")
    args = parser.parse_args()
    for key in ("exe", "cue", "textures", "state"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    data = args.state.read_bytes()
    marker = data.rfind(b"HOST")
    if marker < 0 or data[marker+12:marker+16] != b"TIME":
        parser.error("Expected a USA quicksave with HOST and TIME sections")
    args.start = struct.unpack_from("<q", data, marker+4)[0]
    if args.start not in (9322, 19799):
        parser.error("Use a private 9322 (F5) or 19799 (ladder) copy")
    args.out.mkdir()
    with (args.out / "metrics.csv").open("x", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        if args.distance_probe:
            writer.writerow(("case", "offset", "yellow_pixels"))
            distance_probe(args, writer)
            return
        writer.writerow(("case", "offset", "gray_mean", "shadow_gt8", "delta_gt8"))
        if args.start == 9322:
            pair(args, writer, "fixed", STILL, ["--force-flashlight"])
            pair(args, writer, "live", STILL, [])
        else:
            pair(args, writer, "turn", TURN, ["--force-flashlight",
                 "--mouse", "19815:18:4:0", "--mouse", "19833:34:-4:0"])


if __name__ == "__main__":
    main()
