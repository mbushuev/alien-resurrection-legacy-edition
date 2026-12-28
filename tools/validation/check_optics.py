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
    "soft": (2, ["--no-contrast-lighting"]),
    "softoff": (2, ["--no-contrast-lighting", "--no-lens-flares"]),
    "guest": (1, ["--no-modern-lighting"]),
    "guestoff": (1, ["--no-modern-lighting", "--no-lens-flares"]),
    "depth": (0, ["--no-flashlight-shadows"]),
    "matte": (3, ["--no-light-specular"]),
    "plain3": (3, ["--no-reflections"]),
    "plain4": (4, ["--no-reflections"]),
    "pulse": (3, ["--no-lens-flares"]),
    "pan": (4, AIM),
    "panoff": (4, AIM + ["--no-lens-flares"]),
})
PULSE = range(18, 46)
PAN = [15, 25, 39, 51, 74, 90, 110]


def run(args, key):
    index, options = CASES[key]
    ticks = PULSE if key == "pulse" else PAN if key.startswith("pan") else [27]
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
            # A bright horizontal core should be visible even at normal
            # exposure. Check its location, colour and footprint separately
            # from the cold wall, amber grille and broad white-hot flame.
            blue = d[:, :, 2]
            if blue.max() > 75 or (blue > 8).sum() > blue.size // 100:
                raise ValueError(f"excessive lens streak in {i}")
            if i == 2:
                for y in (130, 188):
                    strip = d[y-6:y+7, 620:875]
                    red, green, peak = strip.max(axis=(0, 1))
                    if not (peak >= 30 and peak > 1.4 * green > 2 * red and
                            (strip[:, :, 2].max(axis=0) > 10).sum() >= 65):
                        raise ValueError(f"missing narrow blue streak at y={y}")
                if blue[220:].max() > 1:
                    raise ValueError("door reflection or gun triggered a streak")
            if (i == 0 and blue.max() > 40) or (i == 1 and blue.max() > 8):
                raise ValueError("excessive response on ladder or wall")
            if i == 3 and (blue[:, :180].max() < 10 or blue[:, 310:].max() > 10):
                raise ValueError("expected a streak at the lamp, not across the fire")
            if i == 4 and d.max() > 1:
                raise ValueError("blue flare on an amber lamp")
        for tick in PAN:
            d = compare("pan", "panoff", tick)
            if d.min() < 0 or d.max() > 1:
                raise ValueError(f"amber lamp triggered a streak during turn at {tick}")
        d = compare("soft", "softoff")
        if d.min() < 0 or not 10 <= d[:, :, 2].max() <= 80:
            raise ValueError("invalid flare response without contrast lighting")
        if compare("guest", "guestoff").any():
            raise ValueError("changed original lighting")
        if (compare("depth", "s0").mean(axis=2) > 8).sum() < 500:
            raise ValueError("missing flashlight shadow")
        d = compare("s3", "matte")
        h, w = d.shape[:2]
        deck = d[h*55//100:h*71//100, w//5:w*4//5]
        # Concentrate the highlight near the light instead of raising
        # the mean across the entire deck as screen reflections did.
        if not (0.8 < deck.mean() < 7 and 4 < np.percentile(deck.mean(axis=2), 95) < 21):
            raise ValueError("deck highlight missing or coating the entire floor")
        fire = compare("s3", "plain3")
        red, green, blue = fire[420:500, 530:755].mean(axis=(0, 1))
        if not (7 < red < 22 and red > green > blue and green > 2):
            raise ValueError("missing or discoloured fire reflection")
        if np.abs(fire[570:635, 450:720]).mean() > 1:
            raise ValueError("secondary copy of flame across the near grating")
        amber = compare("s4", "plain4")
        red, green, blue = amber[460:500, 530:755].mean(axis=(0, 1))
        if not (5 < red < 22 and red > green > blue and green > 1.8 * blue):
            raise ValueError("lost amber reflection or reflected a cool streak")
        for reflected in (fire, amber):
            # A warmer surface suppresses some blue bloom in the composite.
            # The upper right corner of the original box includes the
            # deck above the diagonal barrel. Keep a strict zero on a
            # larger interior patch and check the MSAA edge separately.
            barrel = reflected[585:630, 905:965]
            edge = reflected[585:630, 965:975]
            if np.percentile(reflected.mean(axis=2), 1) < -2 or barrel.any() or np.abs(edge).max() > 1:
                raise ValueError("reflection darkened the scene or leaked onto the gun")
        samples = []
        for tick in PULSE:
            rgb = frame("pulse", tick)
            samples.append([rgb[145:406, 229:421].mean(), rgb[390:437, 530:730].mean(),
                            rgb[271:309, 639:759].mean()])
        if np.abs(np.diff(samples, axis=0))[:, :2].max() > 7:
            raise ValueError("abrupt illumination jump on the post or deck")
        post, _, core = np.ptp(samples, axis=0)
        if post < 1 or core < 5:
            raise ValueError("frozen light or flame animation")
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
