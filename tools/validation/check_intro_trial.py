"""Audit only the 3336 real pictures of the US intro, at matched times."""
import argparse
from contextlib import ExitStack
from fractions import Fraction
import json
from pathlib import Path
import sys

import cv2
import numpy as np

sys.path.append(str(Path(__file__).resolve().parents[1]))
from check_fmv_noise import decode, frame, high, difference
from prepare_fmv import FIELD_HZ


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--report", type=Path, required=True)
    parser.add_argument("--native-only", action="store_true",
                        help="All inputs including the baseline have native cadence.")
    parser.add_argument("--trial-overlay", action="store_true",
                        help="Omit the central Topaz Video AI 7.1.5 mark from both numerical scores.")
    args = parser.parse_args()
    cv2.setNumThreads(1)
    rate = FIELD_HZ/2
    count, lead = 3336, 8
    native = [round(Fraction(lead+i)*60/rate) for i in range(count)]
    rows, edge_rows, levels, modulation = [], [], [], []
    kernel = np.ones((9, 9), np.uint8)
    with ExitStack() as stack:
        # The original trial used a previous 60 Hz render as the first input.
        streams = [stack.enter_context(decode(args.ffmpeg, p)) for p in args.files]
        positions = [0]*len(streams)
        for i in range(count):
            planes = []
            for j, stream in enumerate(streams):
                stop = native[i] if j == 0 and not args.native_only else i+lead
                while positions[j] <= stop:
                    buf = frame(stream, 320, 640)
                    positions[j] += 1
                planes.append(buf)
            # Quiet-region mask shared across all versions, plus an edge
            # contrast measure on the same strong features in every version.
            avg = np.mean([x[0] for x in planes], axis=0, dtype=np.float32).astype(np.uint8)
            low = cv2.blur(avg, (5, 5))
            spread = cv2.morphologyEx(low, cv2.MORPH_GRADIENT, kernel)
            valid = cv2.inRange(low, 21, 228) & cv2.inRange(spread, 0, 12)
            edge = cv2.inRange(spread, 64, 255)
            if args.trial_overlay:
                # The 640x320 analysis grid includes a margin for the filter kernels.
                valid[120:200, 160:480] = edge[120:200, 160:480] = 0
            details = [[high(channel) for channel in f] for f in planes]
            if i:
                still = cv2.inRange(cv2.blur(cv2.absdiff(low, prev), (5, 5)), 0, 2)
                mask = valid & last_valid & still
                pixels = cv2.countNonZero(mask)
                if pixels >= 1024:
                    data = []
                    for old, new in zip(last, details):
                        y, u, v = [difference(a, b, mask) for a, b in zip(old, new)]
                        data += [y, (u+v)*.5]
                    rows.append([i, pixels, *data])
                static_edges = edge & last_edge & still
                if cv2.countNonZero(static_edges) >= 512:
                    values, contrast, relative = [], [], []
                    for old, new in zip(last, details):
                        a, b = [cv2.mean(cv2.absdiff(t[0], 0), mask=static_edges)[0] for t in (old, new)]
                        values.append(abs(a-b))
                        contrast.append(b)
                        relative.append(abs(a-b)/max(1., (a+b)*.5))
                    modulation.append(relative)
                    levels.append(contrast)
                    edge_rows.append([i, *values])
            last, last_valid, last_edge, prev = details, valid, edge, low
        for j, stream in enumerate(streams):
            for _ in range(positions[j], 6780 if j == 0 and not args.native_only else 3381):
                frame(stream, 320, 640)
    r = np.array(rows)
    e = np.array(edge_rows)
    levels = np.array(levels)
    modulation = np.array(modulation)
    strong = levels[:, 0] > 1.0
    result = dict(quiet_pairs=len(r), edge_pairs=len(e), clips={})
    if args.trial_overlay:
        result["ignored_rect_640x320"] = [160, 120, 480, 200]
    for j, path in enumerate(args.files):
        pair = r[:, 2+2*j:4+2*j]
        result["clips"][path.name] = dict(
            quiet_Y_C=np.average(pair, weights=r[:, 1], axis=0).round(5).tolist(),
            p95_Y_C=np.percentile(pair, 95, axis=0).round(5).tolist(),
            median_edge_contrast=round(float(np.median(levels[:, j])), 5),
            median_ratio_to_first=round(float(np.median(levels[strong, j]/levels[strong, 0])), 5),
            p95_relative_edge_change=round(float(np.percentile(modulation[:, j], 95)), 5),
            p95_edge_change=round(float(np.percentile(e[:, j+1], 95)), 5),
            worst_edge_source_frame=int(e[np.argmax(e[:, j+1]), 0]))
    print(json.dumps(result, indent=2))
    with args.report.open("x", encoding="utf-8") as f:
        json.dump(result, f, indent=2)
        f.write("\n")


if __name__ == "__main__":
    main()
