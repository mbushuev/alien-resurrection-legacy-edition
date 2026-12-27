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
    lines = launch(case, cmds + options)
    if not any("GPU device: " + args.driver in line for line in lines):
        raise ValueError(f"GPU driver mismatch, expected {args.driver}")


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


def turn_metrics(base, writer):
    """Measure the same sign and two cap seams across each of three ladders."""
    with Path(__file__).with_name("ladder_turn.csv").open(newline="") as stream:
        samples = {int(k): np.float32(xy).reshape(3, 4, 2)
                   for k, *xy in list(csv.reader(stream))[1:]}
    writer.writerow(("offset", "yellow", "front_chroma", "side_chroma"))
    results = []
    for start in (17, 113, 223):
        series = []
        for k in range(start, start + 21):
            image = cv2.imread(str(base / f"{k}.png"))
            if image is None or image.shape != (1200, 2133, 3):
                raise ValueError(f"Bad capture +{k}")
            row = []
            for i, src in enumerate(samples[k]):
                # Fixed projected corners from the original run. Exclude
                # foreground bars at the bottom of the sign. On each panel
                # measure the overlap with the next panel, away from edges.
                w, h = (120, 120) if i == 0 else (16, 180)
                dst = np.float32([[0, 0], [w, 0], [0, h], [w, h]])
                patch = cv2.warpPerspective(image, cv2.getPerspectiveTransform(src, dst), (w, h))
                if i == 0:
                    b, g, r = cv2.split(patch[4:74, 6:114].astype(float))
                    row.append(int(((r > 25) & (r > 1.3*g) & (r > 4*b)).sum()))
                else:
                    # Normalize out most of the flashlight intensity change.
                    b, g, r = cv2.split(patch[138:170, 4:12].astype(float))
                    row.append(round(float(np.mean((r-b)/(r+g+b+1))), 5))
            writer.writerow([k, *row])
            series.append(row)
        yellow, front, side = np.array(series).T
        peaks = np.abs(np.diff([front, side], axis=1)).max(axis=1)
        results.append((int(yellow.min()), *map(float, peaks)))
        print("ladder", start, "min yellow, max front/side steps", results[-1])
    return results


def distant_turn(args, writer):
    offsets = [k for first in (17, 113, 223) for k in range(first, first+21)]
    capture(args, "stairs", offsets, ["--mouse", "47651:265:12:0"])
    results = turn_metrics(args.out / "stairs", writer)
    if not args.baseline and any(y < 500 or f > 0.03 or s > 0.03 for y, f, s in results):
        raise ValueError("Missing arrow or unstable rail seam during yaw")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "textures", "out", "state"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", choices=("vulkan", "direct3d12"), default="vulkan",
                        help="Require a specific GPU backend in the capture log")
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
    if args.start not in (9322, 19799, 47635):
        parser.error("Use a private 9322 (F5) 19799 (ladder) or 47635 (three ladders) copy")
    args.out.mkdir()
    with (args.out / "metrics.csv").open("x", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        if args.distance_probe:
            writer.writerow(("case", "offset", "yellow_pixels"))
            distance_probe(args, writer)
            return
        if args.start == 47635:
            distant_turn(args, writer)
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
