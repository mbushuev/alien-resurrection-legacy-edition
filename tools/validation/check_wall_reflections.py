"""Private NTSC-U regression for atlas row changes while approaching a wall."""
import argparse
import csv
import struct
from pathlib import Path

import cv2 as cv
import numpy as np

from check_light_walk import capture
from check_temporal_paths import lines, records


def measure(path):
    frame = cv.imread(str(path), cv.IMREAD_GRAYSCALE)
    assert frame is not None and frame.shape == (720, 1280), path
    small = cv.resize(frame, (160, 90), interpolation=cv.INTER_AREA)
    # Pairs of 64x16 patches on opposite sides of the reflected fixture.
    bands = small[48:86].reshape(19, 2, 160).mean(1)
    return np.stack([bands[:, 72:80].mean(1), bands[:, 85:93].mean(1)], axis=1)


def analyse(out, tag):
    profiles = []
    for suffix, ticks in [("", range(150, 340, 3)), ("R", range(342, 491, 3))]:
        a, b = [out / (mode + tag + suffix) for mode in ("wall", "off")]
        left, right = lines(a), lines(b)
        for key in ("game", "basis"):
            assert records(left, key) and records(left, key) == records(right, key), key
        for t in ticks:
            profiles.append(measure(a / f"{t}.png") - measure(b / f"{t}.png"))
    ticks = np.arange(150, 491, 3)
    with (out / (tag + "-profiles.csv")).open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["tick", "band", "left", "right"])
        for t, frame in zip(ticks, profiles):
            for i, row in enumerate(frame):
                writer.writerow([t, i, *row])
    p = np.array(profiles)
    for low, high in ((150, 237), (414, 489)):
        q = p[(ticks >= low) & (ticks <= high)]
        jumps = np.abs(np.diff(q, axis=0))
        print(low, high, "mean reflected level, peak step, steps >=15",
              round(q[:-1].mean(), 2), round(jumps.max(), 2), (jumps >= 15).sum())
    # Near contact the reflection can physically leave the field of view.
    # Check left-right balance only where both halves should be in view.
    for low, high in ((180, 198), (450, 489)):
        q = p[(ticks >= low) & (ticks <= high)]
        contrast = np.abs(q[:, :, 0] - q[:, :, 1])
        print(low, high, "max patch difference", contrast.max())
        assert q.mean() > 25 and contrast.max() < 12, (low, high)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", default="vulkan")
    args = parser.parse_args()
    args.scale = 3
    for key in ("exe", "cue", "states"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    data = (args.states / "slot-05.state").read_bytes()
    marker = data.rfind(b"HOST")
    if marker < 0 or struct.unpack_from("<q", data, marker + 4)[0] != 6873:
        raise ValueError("This route requires slot 05 at tick 6873")
    args.out.mkdir()
    opts = ["--path-tracing", "--path-shadows", "--stick", "+32:272:128:0:128:128",
            "--stick", "+322:184:128:255:128:128"]
    # The executable accepts up to 64 captures in a single run.
    for suffix, ticks in [("", range(150, 340, 3)), ("R", range(342, 491, 3))]:
        for mode, flags in [("wall", []), ("off", ["--no-reflections"])]:
            capture(args, (mode + suffix, 5, 510, ticks, opts + flags))
    analyse(args.out, "")


if __name__ == "__main__":
    main()
