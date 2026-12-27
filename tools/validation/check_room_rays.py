"""Private NTSC-U regression for off-screen geometry, lamp shadows and optical switches.

Use the 27 Dec slots 3, 4 and 8. Requires Python, NumPy, OpenCV and Pillow.
Run in a new directory. No files are written in the save directory.
"""
import argparse
import csv
import re
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import cv2 as cv
import numpy as np

from check_light_walk import capture

TURN = [15, 23, 27, 31, 35, 39, 43, 47, 51, 55, 66, 79, 88, 97, 110]
PITCH = [15, 27, 41, 60, 78, 106, 118, 132, 142, 165, 183, 187, 190, 193,
         196, 199, 202, 205, 208, 211, 217]


def cases():
    down = ["--mouse", "+20:34:0:4", "--mouse", "+66:66:0:-4", "--mouse", "+143:68:0:4"]
    yaw = ["--mouse", "+20:34:5:0", "--mouse", "+70:34:-5:0"]
    for name, opts in [("pitch8", []), ("plain8", ["--no-reflections"]),
                       ("open8", ["--no-room-shadows"]), ("fast8", ["--no-ray-tracing"]),
                       ("basic8", ["--no-contrast-lighting"])]:
        yield name, 8, PITCH, down + opts
    yield "yaw4", 4, TURN, yaw
    yield "yaw4off", 4, TURN, yaw + ["--no-reflections"]
    for idx in (3, 4):
        for name, opts in [("s", []), ("plain", ["--no-reflections"]),
                           ("fast", ["--no-ray-tracing"]),
                           ("bare", ["--no-ray-tracing", "--no-reflections"]),
                           ("grade", ["--no-color-grading"])]:
            yield f"{name}{idx}", idx, [27], opts


def rgb(path):
    im = cv.imread(str(path), cv.IMREAD_COLOR)
    if im is None or im.shape[:2] != (720, 1280):
        raise ValueError(f"Missing or wrong size {path}")
    return im[:, :, ::-1].astype(np.int16)


def registered(root):
    # Register a plane from images without highlights. Measure the centroid
    # of the reflection in its coordinates instead of a fixed screen box.
    def gray(a):
        return cv.cvtColor(a.astype(np.uint8), cv.COLOR_RGB2GRAY)

    first = gray(rgb(root / "yaw4off/15.png"))
    mask = np.zeros(first.shape, np.uint8)
    mask[396:501, 470:855] = 255
    corners = cv.goodFeaturesToTrack(first, 200, .006, 4, mask=mask)
    vv, uu = np.mgrid[390:510, 482:830]
    xy = np.stack((uu, vv), axis=2).astype(np.float32)
    for k in TURN:
        off = rgb(root / f"yaw4off/{k}.png")
        d = rgb(root / f"yaw4/{k}.png") - off
        dest, status, error = cv.calcOpticalFlowPyrLK(
            first, gray(off), corners, None, winSize=(35, 35), maxLevel=4)
        ok = (status[:, 0] > 0) & (error[:, 0] < 16)
        if ok.sum() < 10:
            raise ValueError(f"Lost grille at {k}")
        mat, inliers = cv.findHomography(corners[ok], dest[ok], cv.RANSAC, 1.3)
        if mat is None or inliers.sum() < 10:
            raise ValueError(f"Insufficient coplanar features at {k}")
        p = cv.perspectiveTransform(xy, mat)
        x, y = np.rint(p).astype(int).transpose(2, 0, 1)
        if x.min() < 0 or x.max() >= d.shape[1] or y.min() < 0 or y.max() >= d.shape[0]:
            raise ValueError(f"Grille outside image at {k}")
        r = np.maximum(0, d[y, x, 0] - 3)
        if r.sum() < 1000:
            raise ValueError(f"Lost lamp image at {k}")
        a, c = ((z*r).sum()/r.sum() for z in (uu, vv))
        yield k, int(inliers.sum()), round(a, 2), round(c, 2), round(r.mean(), 3)


def tilt(root):
    # Track the lower edge of the closest bright grille. The first 24 rows
    # include its physical frame. Only evaluate smoothness below that frame.
    for k in PITCH[PITCH.index(118):]:
        a = rgb(root / f"pitch8/{k}.png")
        rows = np.where(a[57:604, 614:691, 0].mean(axis=-1) > 175)[0] + 57
        if not len(rows) or rows.max()+77 >= len(a):
            raise ValueError(f"Missing panel at {k}")
        y = int(rows.max())
        row = [k, y]
        for name in ("plain8", "open8"):
            d = (a - rgb(root / f"{name}/{k}.png"))[y+5:y+77, 540:734, 0]
            m = d[24:].mean(1)
            row += [np.abs(d).mean(), np.std(np.diff(m, 2)), np.max(np.abs(np.diff(m, 2)))]
        yield row


def ramp(root):
    # A shallow change of floor slope spans the corridor at about 90
    # pixels below the fixture. The slope itself should not light up.
    # Compare against a line between two shoulders on the same floor.
    for k in PITCH[PITCH.index(183):]:
        a = rgb(root / f"pitch8/{k}.png")
        d = (a - rgb(root / f"plain8/{k}.png"))[:, :, 0]
        rows = np.where(a[57:604, 614:691, 0].mean(axis=-1) > 175)[0] + 57
        y = int(rows.max())
        row = [k]
        for x0, x1 in ((405, 470), (500, 780), (870, 965)):
            values = d[y+66:y+129, x0:x1].mean(axis=1)
            line = np.linspace(values[:5].mean(), values[-5:].mean(), len(values))
            row.append(float((values-line)[10:-10].max()))
        yield row


def switches(root):
    for i in (3, 4):
        a, off, fast, bare, grade = (rgb(root / f"{name}{i}/27.png")
                                      for name in ("s", "plain", "fast", "bare", "grade"))
        # The nonlinear shoulder makes the double difference an estimate.
        for mode, delta in [("environment", (a-off)-(fast-bare)), ("diffuse", off-bare),
                            ("grading", a-grade), ("reflections", a-off)]:
            yield i, mode, np.abs(delta).mean(), (np.abs(delta).mean(2) > 3).sum(), delta.max()


def measure(root):
    def save(name, header, rows):
        with (root / f"{name}.csv").open("w", newline="") as stream:
            writer = csv.writer(stream)
            writer.writerow(header.split())
            writer.writerows(rows)

    reg = np.array(list(registered(root)))
    profile = np.array(list(tilt(root)))
    optics = list(switches(root))
    strip = np.array(list(ramp(root)))
    save("ramp", "tick left center right", strip)
    save("registered", "tick inliers x y strength", reg)
    save("pitch", "tick y reflection refl_sd refl_max shadow shadow_sd shadow_max", profile)
    save("switches", "slot mode mean_abs pixels_gt3 max", optics)
    drift = np.ptp(reg[:, 2:], axis=0)
    # The light appears just before +132. Let its nine-flip ramp settle.
    # From +142 the casters must continue to matter out of frame.
    shadow = profile[profile[:, 0] >= 142, 5]
    print("Registered range", drift, "shadow", shadow.min(), shadow.max(),
          "row residual", profile[:, 3].mean())
    print("Ramp excess in red codes", strip[:, 1:].max(axis=0))
    if strip[:, 1:].max() > 4:
        raise ValueError("Horizontal ridge in the floor reflection below the grille")
    if np.any(drift > [4, 2, 1.5]):
        raise ValueError("Lamp image moved across the deck or changed abruptly")
    if shadow.min() < 3 or shadow.min() < shadow.max()*0.7:
        raise ValueError("Lost off-screen shadow caster")
    if any(mean < .02 or peak < 3 for _, _, mean, _, peak in optics):
        raise ValueError(f"No response to an optical switch {optics}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument("--"+key, type=Path)
    parser.add_argument("--driver", default="vulkan", choices=["vulkan", "direct3d12"])
    parser.add_argument("--measure", type=Path)
    parser.add_argument("--path-tracing", action="store_true")
    args = parser.parse_args()
    if args.measure:
        return measure(args.measure)
    if not all([args.exe, args.cue, args.states, args.out]):
        parser.error("--exe --cue --states --out required for capture")
    args.exe, args.cue, args.states = (p.resolve(strict=True) for p in (args.exe, args.cue, args.states))
    args.scale = 3
    args.out.mkdir()

    def run(job):
        name, idx, ticks, opts = job
        if args.path_tracing and "--no-ray-tracing" not in opts:
            opts = opts+["--path-tracing"]
        capture(args, (name, idx, ticks[-1]+6, ticks, opts+["--trace-controls"]))
        log = (args.out / name / "run.log").read_text(encoding="utf-8", errors="replace")
        if "--path-tracing" in opts and "--no-contrast-lighting" not in opts:
            if not re.search(r"\[I path \] section \w+ rooms \d+ faces \d+", log):
                raise ValueError(f"No section geometry for {name}")
        if f"GPU device: {args.driver}" not in log:
            raise ValueError(f"Wrong GPU backend for {name}")

    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(run, cases()))
    measure(args.out)


if __name__ == "__main__":
    main()
