"""NTSC-U private light fixtures. Uses the 3, 4, 6, 7 saves from the 27 Dec walk."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np
from PIL import Image

from check_light_walk import WALK, capture


HOLD = [72, 100, 161, 205, 225]
TURN = ["--mouse", "+20:34:11:0", "--mouse", "+227:34:-11:0"]


def check_panels(root):
    def frame(name, tick):
        with Image.open(root / name / f"{tick}.png") as im:
            return np.array(im.convert("RGB"), np.int16)

    # After the fast pan the ceiling lamps are outside the frustum, but
    # their pool of light is still on the visible part of the floor.
    strength = []
    with (root / "panels.csv").open("x", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["tick", "mean_abs_rgb", "pixels_above_3"])
        for tick in HOLD:
            effect = np.abs(frame("swing4", tick)-frame("swing4off", tick))
            count = np.count_nonzero(effect.mean(axis=2) > 3)
            strength.append(effect.mean())
            writer.writerow([tick, round(strength[-1], 5), count])
            if count < 10000:
                raise ValueError(f"Off-screen highlight lost at +{tick}")
    if min(strength) < 0.1 or np.ptp(strength) > 0.03 * max(strength):
        raise ValueError(f"Unstable off-screen highlight {strength}")
    # No point-light cubes in this fixture. A depth map stuck at zero
    # would light straight through the housing and the nearby geometry.
    normal = frame("swing4", 15)
    open_light = frame("open4", 15)
    diff = (open_light - normal).mean(axis=2)
    occluded = np.count_nonzero(diff > 3)
    print("Off-screen reflection", np.round(strength, 4), "shadowed pixels", occluded)
    if occluded < 3000 or np.count_nonzero(diff < -3) > 100:
        raise ValueError("Missing or inverted area-light shadows")


def routes():
    for index in (3, 4, 6, 7):
        yield f"yaw{index}", index, 93, [16, 42, 87], ["--mouse", "+20:34:5:0", "--mouse", "+70:34:-5:0"]
        yield f"walk{index}", index, 106, [16, 100], WALK
    yield "pitch4", 4, 93, [16, 42, 87], ["--mouse", "+20:35:0:5", "--mouse", "+70:34:0:-5"]


def drift(log):
    # Reconstruct the scene positions independently from the uniform
    # centers actually sent to the panel pass. Ignore pre-restore draws.
    basis = {}
    groups = {}
    for line in log.splitlines():
        if line.startswith("[I basis] "):
            frame, flip, *data = line.split()[2:]
            if int(frame) > 1000:
                basis[flip] = np.array(data[:12], float).reshape(3, 4)
        if line.startswith("[I panel] "):
            flip, *data = line.split()[2:]
            if flip in basis:
                groups.setdefault(flip, []).append(data[:3])
    if len(groups) < 80:
        raise ValueError("Too few frames with panel and camera traces")
    transforms = np.stack([basis[k] for k in groups])
    motion = np.linalg.norm((transforms-transforms[0]).reshape(len(groups), -1), axis=1)
    if motion.max() < 500:
        raise ValueError("No substantial camera movement")
    # Follow the nearest candidate to the original center. A missing
    # fixture fails too. Do not assume that panel indices are persistent.
    errors = []
    for m, points in zip(transforms, groups.values()):
        world = np.linalg.solve(m[:, :3], (np.array(points, float) - m[:, 3]).T).T
        if not errors:
            reference = world[0]
        errors.append(np.linalg.norm(world-reference, axis=1).min())
    return len(errors), max(errors)


def responses(log):
    changes = []
    for line in log.splitlines():
        if "ACT_FLASHLIGHT ->" in line:
            changes.append([])
        elif changes and line.startswith("[I light] "):
            changes[-1].append(int(line.split()[3]))
    return changes


def check_switch(root):
    levels = responses((root / "toggle/run.log").read_text(encoding="utf-8", errors="replace"))
    rise = [1000 * i for i in range(1, 11)]
    fall = [8333, 6667, 5000, 3333, 1667, 0]
    if len(levels) != 2 or levels[0][:10] != rise or levels[1][:6] != fall:
        raise ValueError(f"Incorrect lamp response {levels}")
    rapid = responses((root / "quick/run.log").read_text(encoding="utf-8", errors="replace"))
    if (len(rapid) != 4 or rapid[0] != rise[:6] or rapid[1][:4] != [4333, 2667, 1000, 0]
            or rapid[2][:10] != rise or rapid[3][:6] != fall):
        raise ValueError(f"Incorrect response to repeated switches {rapid}")
    # Separate the gun from a fixed strip of floor under the light.
    def sample(tick):
        with Image.open(root / f"toggle/{tick}.png") as im:
            if im.size != (1280, 720):
                raise ValueError("Needs 3x, 16:9")
            a = np.array(im.convert("RGB"), float)
        return a[480:530, 330:670].mean(), a[585:630, 925:975].mean()
    before, during, after = np.array([sample(i) for i in (14, 71, 95)])
    print("Floor / gun", before.round(2), during.round(2), after.round(2))
    if during[0]-before[0] < 5 or not 1 < during[1]-before[1] < 18 or np.abs(after-before).max() > 1:
        raise ValueError("Lost beam, excessive gun light or residual lighting")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", default="vulkan", choices=("vulkan", "direct3d12"))
    parser.add_argument("--jobs", default=2, type=int)
    args = parser.parse_args()
    args.scale = 3
    for key in ("exe", "cue", "states"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.out.mkdir()
    tests = list(routes()) + [
        ("swing4", 4, 286, [15, *HOLD, 280], TURN),
        ("swing4off", 4, 286, [15, *HOLD, 280], TURN + ["--no-reflections"]),
        ("open4", 4, 22, [15], ["--no-room-shadows"]),
        ("toggle", 4, 101, [14, 22, 27, 37, 71, 81, 86, 95],
         ["--trace-controls", "--press", "+19:flashlight:4", "--press", "+78:flashlight:5"]),
        ("quick", 4, 110, [14, 41, 73], ["--trace-controls", "--press", "+19:flashlight:3",
         "--press", "+25:flashlight:3", "--press", "+30:flashlight:3", "--press", "+52:flashlight:3"]),
    ]
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        list(pool.map(lambda spec: capture(args, spec), tests))
    with (args.out / "anchors.csv").open("x", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["case", "frames", "max_error_world_units"])
        for name, *_ in routes():
            log = (args.out / name / "run.log").read_text(encoding="utf-8", errors="replace")
            count, error = drift(log)
            writer.writerow([name, count, round(error, 4)])
            # Trace positions are rounded to the nearest GTE unit.
            if error > 0.4:
                raise ValueError(f"World position drift in {name} ({error})")
    check_switch(args.out)
    check_panels(args.out)


if __name__ == "__main__":
    main()
