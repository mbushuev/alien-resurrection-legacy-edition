"""Independently register selected native intro areas and measure high-frequency change."""
import argparse
from contextlib import ExitStack
import json
from pathlib import Path

import cv2
import numpy as np

from check_fmv_noise import decode, frame


# Source frames, inclusive. Positions at half the output resolution.
AREAS = [
    ("floor", 485, 524, 95, 195, 545, 300),
    ("steam", 626, 694, 60, 195, 580, 302),
    ("tank", 849, 884, 255, 91, 345, 189),
    ("table", 968, 1055, 245, 45, 360, 207),
    ("focus", 1212, 1244, 125, 0, 277, 153),
    ("backlight", 2265, 2326, 126, 62, 480, 244),
]


def audit(exe, paths, trial_overlay=False):
    # Separate Farneback fit to the mean of both renders. Avoid using the
    # restoration pass's own flow, residual or confidence for evaluation.
    prev = None
    data = {a[0]: [] for a in AREAS}
    with ExitStack() as stack:
        decoders = [stack.enter_context(decode(exe, p)) for p in paths]
        for n in range(3381):
            luma = [frame(reader, 320, 640)[0] for reader in decoders]
            area = next((a for a in AREAS if a[1] <= n-8 <= a[2]), None)
            if area is None:
                prev = None
                continue
            name, _, _, left, top, right, bottom = area
            pad = 12
            x, y = max(left-pad, 0), max(top-pad, 0)
            gray = [t[y:bottom+pad, x:right+pad].astype(np.float32) for t in luma]
            avg = cv2.GaussianBlur((gray[0]+gray[1])*.5, (5, 5), 1.1)
            hp = [g-cv2.GaussianBlur(g, (9, 9), 1.75) for g in gray]
            if prev is not None:
                old, last = prev
                h, w = avg.shape
                coords = np.indices((h, w), np.float32)[::-1].transpose(1, 2, 0)
                v = cv2.calcOpticalFlowFarneback(avg, old, None, .5, 4, 15, 4, 5, 1.2, 0)
                uv = coords+v
                def warp(image):
                    return cv2.remap(image, uv, None, cv2.INTER_CUBIC, borderMode=cv2.BORDER_REPLICATE)
                mask = np.zeros_like(avg, dtype=np.uint8)
                mask[max(4, top-y):bottom-y, left-x:right-x] = 1
                contrast = cv2.morphologyEx(avg, cv2.MORPH_GRADIENT, np.ones((7, 7), np.uint8))
                mask[(contrast < 16) | (cv2.blur(np.abs(warp(old)-avg), (5, 5)) > 5)] = 0
                mask[(uv[:, :, 1] < 2) | (uv[:, :, 1] > h-3) |
                     (uv[:, :, 0] < 2) | (uv[:, :, 0] > w-3)] = 0
                if trial_overlay:
                    # Reject samples near the logo in either frame of a motion pair.
                    for points in (coords, uv):
                        cx, cy = points[:, :, 0]+x, points[:, :, 1]+y
                        mask[(cx >= 160) & (cx < 480) & (cy >= 120) & (cy < 200)] = 0
                if cv2.countNonZero(mask) >= 160:
                    scores = []
                    for a, b in zip(hp, last):
                        aligned = warp(b)
                        level = cv2.mean((np.abs(a)+np.abs(aligned))*.5, mask)[0]
                        change = cv2.mean(np.abs(a-aligned), mask)[0]
                        scores += [level, change, change/max(level, .1)]
                    data[name].append(scores)
            prev = avg, hp
    return {name: {"pairs": len(values),
                   "median_level_change_relative": np.median(values, axis=0).round(4).reshape(2, 3).tolist() if values else None}
            for name, values in data.items()}


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs=2, type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--trial-overlay", action="store_true",
                        help="Omit the central Topaz Video AI 7.1.5 mark from both numerical scores.")
    args = parser.parse_args()
    cv2.setNumThreads(1)
    report = audit(args.ffmpeg, args.files, args.trial_overlay)
    if args.trial_overlay:
        report["ignored_rect_640x320"] = [160, 120, 480, 200]
    with args.report.open("x", encoding="utf-8") as file:
        json.dump(report, file, indent=2)
        file.write("\n")
    for title, result in report.items():
        print(title, result)
