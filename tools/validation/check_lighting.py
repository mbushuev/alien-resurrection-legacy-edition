"""Private USA light and switch regression. Keep input states outside the repo."""
import argparse
import csv
from pathlib import Path
import struct
import wave

from check_light_anchors import responses

import cv2
import numpy as np

from check_frame_time import launch


def capture(args, name, state, start, offsets, options):
    opts = ["--trace-lighting", "--trace-controls", "--trace-av",
            "--load-state", f"800:{state}", "--frames", str(start + max(offsets) + 7)]
    for f in offsets:
        opts += ["--shot", f"{start + f}:{f}.png"]
    case = argparse.Namespace(**vars(args))
    case.state, case.out = state, args.out / name
    case.modern, case.full_depth, case.window = True, True, False
    return launch(case, opts + options)


def gray(root, f):
    img = cv2.imread(str(root / f"{f}.png"))
    if img is None or img.shape[:2] != (1200, 2133):
        raise ValueError(f"Missing or unexpected capture in {root} at {f}")
    return cv2.cvtColor(img, cv2.COLOR_BGR2GRAY).astype(np.int16)


def envelope(args, writer):
    data = args.blood.read_bytes()
    marker = data.rfind(b"HOST")
    if marker < 0 or data[marker+12:marker+16] != b"TIME":
        raise ValueError("Missing state time")
    start, = struct.unpack_from("<q", data, marker+4)
    if start not in (41536, 83553):
        raise ValueError("Expected the blood or amber grille fixture with the lamp off")
    frames = [14, 24, 27, 35, 75, 87, 94, 132, 218]
    log = capture(args, "switch", args.blood, start, frames, [
        "--press", f"{start+19}:flashlight:4", "--press", f"{start+82}:flashlight:4", "--wav", "mix.wav"])
    levels = responses("\n".join(log))
    if (len(levels) != 2 or levels[0][:10] != list(range(1000, 10001, 1000))
            or levels[1][:6] != [8333, 6667, 5000, 3333, 1667, 0] or any(levels[1][6:])):
        raise ValueError("Expected a ten-field rise and six-field fall")
    means = {}
    for f in frames:
        a = gray(args.out / "switch", f)
        means[f] = round(float(a.mean()), 3)
        writer.writerow(["switch", f, means[f], (a >= 245).sum(), "", ""])
    print("Gray means", means)
    if not (means[14] < means[24] < means[27] < means[35]
            and means[75] > means[87] > means[94]
            and all(abs(means[14]-means[f]) < 1 for f in (94, 132, 218))):
        raise ValueError("Flashlight ramp or switch-off discontinuity")
    with wave.open(str(args.out / "switch" / "mix.wav")) as audio:
        if (audio.getframerate(), audio.getsampwidth(), audio.getnchannels()) != (44100, 2, 2):
            raise ValueError("Unexpected mix format")
        peak = int(np.abs(np.frombuffer(audio.readframes(audio.getnframes()), "<i2").astype(np.int32)).max())
        print("Stereo peak", peak)
        if not 0 < peak < 32767:
            raise ValueError("Silent or clipped mix")


def ladder(args, writer):
    frames = [14, 26, 34, 49, 66, 100, 126]
    opts = ["--force-flashlight", "--mouse", "19815:18:4:0", "--mouse", "19833:34:-4:0"]
    capture(args, "shadow", args.arrow, 19799, frames, opts)
    capture(args, "plain", args.arrow, 19799, frames, opts + ["--no-flashlight-shadows"])
    previous = None
    for f in frames:
        a = gray(args.out / "shadow", f)
        diff = gray(args.out / "plain", f) - a
        area = int((diff > 8).sum())
        print("Ladder", f, "pixels darker by >8", area, "peak", int(diff.max()))
        writer.writerow(["shadow", f, round(float(a.mean()), 3), (a >= 245).sum(), area, diff.max()])
        if area < 1000 or area > a.size // 4:
            raise ValueError("Absent or oversized ladder shadow")
        if f == 100:
            previous = diff
        if f == 126:
            changed = int((np.abs(previous - diff) > 2).sum())
            print("Stationary shadow changes >2", changed)
            if changed > 30:
                raise ValueError("Unstable stationary shadow")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "textures", "out", "blood", "arrow"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    for key in ("exe", "cue", "textures", "blood", "arrow"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.out.mkdir()
    with (args.out / "metrics.csv").open("x", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["case", "offset", "mean_gray", "pixels_ge245", "shadow_pixels_gt8", "max_shadow"])
        envelope(args, writer)
        ladder(args, writer)


if __name__ == "__main__":
    main()
