"""Compare decoded 60 Hz pairs in a shared, quiet-region mask. No reference master required.

Both arguments are package directories containing checks.json and movies/.
The measurements include motion, encoding errors and lost detail as well
as noise. Always review the worst intervals and high-contrast edges too.
"""
import argparse
import csv
from contextlib import contextmanager
import json
from pathlib import Path
import subprocess

import cv2
import numpy as np


@contextmanager
def decode(exe, path):
    # All packs use 4:2:0. Halving luma also brings it to the chroma grid.
    command = [exe, "-hide_banner", "-nostdin", "-v", "error", "-xerror", "-threads", "3",
               "-i", path, "-an", "-filter_threads", "1",
               "-vf", "scale=iw/2:ih/2:flags=area", "-fps_mode", "passthrough",
               "-pix_fmt", "yuv444p", "-f", "rawvideo", "-"]
    with subprocess.Popen(command, stdout=subprocess.PIPE) as p:
        try:
            yield p.stdout
            if p.stdout.read(1):
                raise ValueError(f"{path} contains extra frames")
            if p.wait():
                raise RuntimeError(f"Decode failed for {path}")
        finally:
            if p.poll() is None:
                p.terminate()


def frame(stream, h, w):
    raw = stream.read(3*h*w)
    if len(raw) != 3*h*w:
        raise EOFError("Early end in paired video")
    return np.frombuffer(raw, np.uint8).reshape((3, h, w))


def high(y):
    # Signed local high-frequency signal, in 8-bit limited-range units.
    return cv2.subtract(y, cv2.blur(y, (7, 7)), dtype=cv2.CV_16S)


def difference(a, b, mask):
    return cv2.mean(cv2.absdiff(a, b), mask=mask)[0]


def score(path_a, path_b, info, exe, writer):
    h, w = info["height"]//2, info["width"]//2
    roll = []
    kernel = np.ones((9, 9), np.uint8)
    with decode(exe, path_a) as s0, decode(exe, path_b) as s1:
        for i in range(info["frames"]):
            frames = [frame(s, h, w) for s in (s0, s1)]
            avg = cv2.addWeighted(frames[0][0], 0.5, frames[1][0], 0.5, 0)
            low = cv2.blur(avg, (5, 5))
            spread = cv2.morphologyEx(low, cv2.MORPH_GRADIENT, kernel)
            details = [[high(channel) for channel in f] for f in frames]
            valid = cv2.bitwise_and(cv2.inRange(low, 21, 228), cv2.inRange(spread, 0, 12))
            if i:
                # Reject blocks with camera/object motion, cuts or exposure changes.
                still = cv2.inRange(cv2.blur(cv2.absdiff(low, prev), (5, 5)), 0, 2)
                mask = valid & last_valid & still
                pixels = cv2.countNonZero(mask)
                if pixels >= w*h*.005:
                    data = []
                    for old, new in zip(last, details):
                        y, u, v = [difference(a, b, mask) for a, b in zip(old, new)]
                        data += [y, (u+v)*0.5]
                    writer.writerow([info["id"], i, pixels, *[round(x, 6) for x in data]])
                    roll.append([i, pixels, *data])
            prev, last, last_valid = low, details, valid
    if not roll:
        return {"pairs": 0}
    rows = np.array(roll)
    new_worst = rows[np.argmax(rows[:, 4]), 0]
    return dict(pairs=len(rows), eligible_pixels=int(rows[:, 1].sum()),
                mean=np.average(rows[:, 2:], weights=rows[:, 1], axis=0).round(5).tolist(),
                p95=np.percentile(rows[:, 2:], 95, axis=0).round(5).tolist(),
                peak_new_y_frame=int(new_worst))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("old", type=Path)
    parser.add_argument("new", type=Path)
    parser.add_argument("report", type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--ids", nargs="+", type=int)
    args = parser.parse_args()
    cv2.setNumThreads(1)
    def clips(pack):
        return {r["id"]: r for r in json.loads((pack/"checks.json").read_text(encoding="utf-8"))}
    a, b = clips(args.old), clips(args.new)
    columns = ["old_Y", "old_C", "new_Y", "new_C"]
    ids = args.ids or sorted(a)
    report = {"columns": columns, "clips": {}}
    with args.report.with_suffix(".csv").open("x", encoding="utf-8", newline="") as f:
        writer = csv.writer(f)
        writer.writerow(["id", "frame", "pixels", *columns])
        for mid in ids:
            if any(a[mid][k] != b[mid][k] for k in ("width", "height", "frames", "pcm")):
                raise ValueError(f"Clip {mid} has different dimensions, length or PCM")
            files = [p/"movies"/f"{mid}.mkv" for p in (args.old, args.new)]
            row = score(*files, a[mid], args.ffmpeg, writer)
            report["clips"][mid] = row
            print(mid, row, flush=True)
    args.report.with_suffix(".json").write_text(json.dumps(report, indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    main()
