"""Private NTSC-U optical effects regression using the light-walk states.

Requires the F5 ladder and slots 1 (breach), 2 (door), 3 (flame), 4
(grille) and 5 (3.1). Captures stay in a new private output directory.
Use --measure to repeat the checks on previously captured frames.
"""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

from check_light_walk import AIM, capture


CASES = {f"s{i}": (i, []) for i in range(6)}
CASES.update({f"off{i}": (i, ["--no-lens-flares"]) for i in range(5)})
CASES.update({
    "soft": (1, ["--no-contrast-lighting"]),
    "softoff": (1, ["--no-contrast-lighting", "--no-lens-flares"]),
    "guest": (1, ["--no-modern-lighting"]),
    "guestoff": (1, ["--no-modern-lighting", "--no-lens-flares"]),
    "depth": (0, ["--no-flashlight-shadows"]),
    "matte": (3, ["--no-light-specular"]),
    "plain3": (3, ["--no-reflections"]),
    "plain4": (4, ["--no-reflections"]),
    "pan": (4, AIM),
    "panoff": (4, AIM + ["--no-lens-flares"]),
})
PAN = [15, 25, 39, 51, 74, 90, 110]


def run(args, key):
    index, options = CASES[key]
    ticks = PAN if key.startswith("pan") else [27]
    capture(args, (key, index, ticks[-1]+8, ticks, options))
    log = (args.out / key / "run.log").read_text(encoding="utf-8", errors="replace")
    if f"GPU device: {args.driver}" not in log:
        raise ValueError(f"{key} did not use {args.driver}")


def measure(root):
    def frame(key, tick):
        with Image.open(root / key / f"{tick}.png") as im:
            return np.array(im.convert("RGB"), np.int16)

    with (root / "optics.csv").open("w", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["on", "off", "tick", "mean_abs", "pixels_gt8", "max_r", "max_g", "max_b"])

        def compare(a, b, tick=27):
            delta = frame(a, tick) - frame(b, tick)
            peak = np.max(np.abs(delta), axis=(0, 1))
            writer.writerow([a, b, tick, round(np.abs(delta).mean(), 5),
                             (np.abs(delta).max(axis=2) > 8).sum(), *peak])
            return delta

        for i in range(5):
            d = compare(f"s{i}", f"off{i}")
            if d.min() < 0:
                raise ValueError(f"lens flare darkened the scene in {i}")
            # The beam on a wall and the floor grille used to trigger
            # 71 and 60 levels of blue. Keep one positive hot-core control.
            if d.max() > 12 or (d.max(axis=2) > 3).sum() > 2000:
                raise ValueError(f"excessive lens streak in {i}")
            if i == 3 and d[:, :, 2].max() < 2:
                raise ValueError("no response at the clipped white core")
            if i == 4 and d.max() > 1:
                raise ValueError("blue flare on an amber lamp")
        for tick in PAN:
            d = compare("pan", "panoff", tick)
            if d.min() < 0 or d.max() > 1:
                raise ValueError(f"amber lamp triggered a streak during turn at {tick}")
        d = compare("soft", "softoff")
        if d.min() < 0 or not 0 < d.max() <= 8:
            raise ValueError("invalid flare response without contrast lighting")
        if compare("guest", "guestoff").any():
            raise ValueError("changed original lighting")
        if (compare("depth", "s0").mean(axis=2) > 8).sum() < 500:
            raise ValueError("missing flashlight shadow")
        d = compare("s3", "matte")
        h, w = d.shape[:2]
        deck = d[h*55//100:h*71//100, w//5:w*4//5]
        # --no-light-specular removes direct specular too. Keep this
        # historical comparison, then isolate the reflected light.
        if not (12 < deck.mean() < 28 and 30 < np.percentile(deck.mean(axis=2), 95) < 70):
            raise ValueError("deck highlight missing or overexposed")
        fire = compare("s3", "plain3")
        hot = fire[380:440, 540:730].mean(axis=(1, 2))
        if hot.mean() < 15 or np.max(np.abs(np.diff(hot, n=2))) > 10:
            raise ValueError("weak or discontinuous reflection below the flame")
        if fire[490:580, 540:730].mean() > 2:
            raise ValueError("secondary copy of flame across the near grating")
        amber = compare("s4", "plain4")
        red, green, blue = amber[520:560, 530:755].mean(axis=(0, 1))
        if not (red > 2.5 and red > green > blue and green > 1.8 * blue):
            raise ValueError("lost amber reflection or reflected a cool streak")
        for reflected in (fire, amber):
            if reflected.min() < 0 or reflected[585:630, 925:975].any():
                raise ValueError("SSR darkened the scene or leaked onto the gun")
        # A patch of shadowed wall just above the barrels. Sampling the
        # finished gun as scene light roughly doubles this patch's mean.
        if frame("s4", 27)[540:565, 935:975].mean() > 20:
            raise ValueError("weapon colour leaking into wall bloom")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--measure", action="store_true")
    for option in ("exe", "cue", "states"):
        parser.add_argument("--" + option, type=Path)
    parser.add_argument("--driver", choices=("vulkan", "direct3d12"), default="vulkan")
    parser.add_argument("--jobs", type=int, default=1)
    args = parser.parse_args()
    args.scale = 3
    if not args.measure:
        for option in ("exe", "cue", "states"):
            if not getattr(args, option):
                parser.error(f"--{option} required for capture")
            setattr(args, option, getattr(args, option).resolve(strict=True))
        args.out.mkdir()
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            list(pool.map(lambda key: run(args, key), CASES))
    measure(args.out)
    print(args.out / "optics.csv")


if __name__ == "__main__":
    main()
