"""Measure the first USA attract loop by ordered picture changes.

Inputs from demo_capture.py and capture_duck.py --gpu --demo stay local.
Only the numeric CSV is suitable for the repository. No spatial warping,
search for nearest poses or time scaling is applied.
"""
import argparse
import csv
from pathlib import Path

import cv2
import numpy as np


def small(bgr):
    return cv2.resize(bgr, (160, 120), interpolation=cv2.INTER_AREA)


def load(path):
    if path.suffix == ".npz":
        with np.load(path) as src:
            return src["images"], src["index"]
    if path.is_file():
        video = cv2.VideoCapture(str(path))
        try:
            fps = video.get(cv2.CAP_PROP_FPS)
            # The reference helper stops at menu Play + 75s. Include both
            # transitions around the demo without decoding the entire FMV.
            start = int(video.get(cv2.CAP_PROP_FRAME_COUNT) - 75*fps) + 2174
            if not (59 < fps < 61 and start >= 0):
                raise ValueError("Expected 60 Hz reference with the full first demo")
            if not video.set(cv2.CAP_PROP_POS_FRAMES, start):
                raise ValueError("Cannot seek in reference")
            frames = []
            while True:
                ok, frame = video.read()
                if not ok:
                    break
                frames.append(small(frame))
        finally:
            video.release()
        return np.stack(frames), np.arange(start, start + len(frames))
    paths = sorted(path.glob("demo_*.png"))
    if paths != [path / f"demo_{i:04d}.png" for i in range(2000)]:
        raise ValueError("Expected 2000 consecutive Reborn VBlank images")
    frames = [small(cv2.imread(str(p))) for p in paths]
    return np.stack(frames), np.arange(3000, 5000)


def gray(images):
    return np.stack([cv2.cvtColor(a, cv2.COLOR_BGR2GRAY) for a in images])


def reduce_capture(src, dest):
    pictures, idx = load(src)
    with dest.open("xb") as out:
        np.savez(out, images=pictures, index=idx)


def poses(path):
    pictures, idx = load(path)
    y = gray(pictures)
    if len(idx) != len(y) or not np.all(np.diff(idx) == 1):
        raise ValueError(f"{path.name} has missing frames")
    delta = np.array([cv2.absdiff(a, b).mean() for a, b in zip(y, y[1:])])
    changes = np.flatnonzero(delta > 0.8) + 1
    # Guard the specific USA route. Exclude fade-in and two transitions
    # back to the menu. A dropped or additional change needs investigation.
    if len(changes) != 706:
        raise ValueError(f"{path.name} has {len(changes)} changes, expected 706")
    k = changes[1:-2]
    return idx[k], y[k].astype(np.float32)


def compare(ref, arle):
    ri, r = ref
    ai, a = arle
    phase = (ai - ai[0]) - (ri - ri[0])
    diff = a - r
    light = diff.mean((1, 2))
    mae = np.abs(diff).mean((1, 2))
    # Includes the weapon, nearby floor, flashes and enemies.
    lower = np.abs(diff[:, 80:]).mean((1, 2))
    x = a - a.mean((1, 2), keepdims=True)
    y = r - r.mean((1, 2), keepdims=True)
    denom = x.std((1, 2)) * y.std((1, 2))
    corr = (x*y).mean((1, 2)) / np.maximum(denom, 1e-8)
    print(f"{len(phase)} poses, elapsed refreshes {ai[-1]-ai[0]} vs {ri[-1]-ri[0]}, "
          f"end {phase[-1]:+d}, max {abs(phase).max()}, mean abs {abs(phase).mean():.4f}, "
          f"matching holds {(np.diff(phase)==0).sum()}/{len(phase)-1}")
    print(f"Mean luma error {light.mean():+.4f}, mean absolute {abs(light).mean():.4f}, "
          f"change MAE {abs(np.diff(light)).mean():.4f}, spatial MAE {mae.mean():.4f}, "
          f"p95 {np.percentile(mae,95):.4f}, lower third {lower.mean():.4f}, "
          f"median correlation {np.median(corr):.4f}")
    return zip(range(len(ai)), ri, ai, phase, light, mae, lower, corr)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="action", required=True)
    reduce = commands.add_parser("reduce", help="cache local thumbnails in NPZ")
    reduce.add_argument("source", type=Path)
    reduce.add_argument("dest", type=Path)
    check = commands.add_parser("compare")
    check.add_argument("reference", type=Path)
    check.add_argument("arle", metavar="reborn", type=Path)
    check.add_argument("--csv", type=Path, help="new file for per-pose measurements")
    args = parser.parse_args()
    if args.action == "reduce":
        reduce_capture(args.source, args.dest)
        return
    rows = compare(poses(args.reference), poses(args.arle))
    if args.csv:
        with args.csv.open("x", encoding="utf-8", newline="") as out:
            writer = csv.writer(out, lineterminator="\n")
            writer.writerow(["pose", "duck_video_frame", "arle_vblank", "phase_refresh",
                             "luma_bias", "luma_mae", "lower_third_mae", "correlation"])
            for index, ri, ai, phase, *metrics in rows:
                writer.writerow([index, ri, ai, phase, *(f"{v:.5f}" for v in metrics)])


if __name__ == "__main__":
    main()
