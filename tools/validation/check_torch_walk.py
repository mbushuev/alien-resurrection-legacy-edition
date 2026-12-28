"""Private NTSC-U torch comparison on the cross-brace and moving lamp routes.

Supply a directory of copied states. Never run against arbitrary slots. The
assertions cover the named captures, not general lighting or input latency.
"""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import struct

import numpy as np
from PIL import Image

from check_light_walk import capture, TORCH
from check_shadow_modes import records

DISTANCE = ["--stick", "+40:74:128:255:128:128", "--stick", "+132:73:128:0:128:128"]
PAN = ["--mouse", "+43:24:-4:2", "--mouse", "+88:24:4:-2"]
PATH = ["--path-tracing", "--path-shadows"]
UNBLOCKED = ["--no-flashlight-shadows"]
WALK = ["--stick", "+32:150:128:0:128:128"]


def specs():
    for name, options in (("", []), ("light", TORCH), ("walk", WALK), ("lightwalk", WALK + TORCH)):
        yield "9" + name, 9, 170, range(24, 88), PATH + options
    for name, options in (("", []), ("nolamp", UNBLOCKED), ("maps", ["--no-path-shadows"])):
        yield "6lightdist" + name, 6, 224, range(35, 222, 3), PATH + TORCH + DISTANCE + options
    for name, options in (("", []), ("nolamp", UNBLOCKED)):
        yield "9lightseam" + name, 9, 180, range(35, 155, 2), PATH + TORCH + PAN + options
    for slot in (6, 8):
        for name, options in (("", []), ("light", TORCH)):
            yield str(slot) + name, slot, 106, [28, 42, 66, 92], PATH + options


def luma(folder, tick):
    with Image.open(folder / f"{tick}.png") as im:
        assert im.size == (1280, 720)
        return np.asarray(im.convert("L"), dtype=np.int16)


def analyse(out):
    for name, _, _, ticks, _ in specs():
        folder = out / name
        pt, direct, beam = map(int, list(records(folder, "shadow"))[-1][2:5])
        assert pt and direct == int("maps" not in name), name
        assert beam == int("light" in name and "nolamp" not in name), name
        assert all((folder / f"{t}.png").exists() for t in ticks)
    for left, right in (("9", "9light"), ("9walk", "9lightwalk"),
                        ("6lightdist", "6lightdistnolamp"), ("6lightdist", "6lightdistmaps"),
                        ("9lightseam", "9lightseamnolamp")):
        a = list(records(out / left, "basis"))
        assert a and a == list(records(out / right, "basis")), (left, right)
    with (out / "torch.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow("tick left right ceiling floor centre clipped_percent".split())
        rows = []
        for tick in range(35, 88):
            on = luma(out / "9light", tick)
            delta = on - luma(out / "9", tick)
            values = [roi.mean() for roi in (delta[160:458, 135:372], delta[180:445, 950:1160],
                                              delta[85:180, 425:820], delta[495:642, 270:750],
                                              delta[226:388, 550:730])]
            rows.append([*values, 100 * np.mean(on[115:568, 135:1120] >= 247)])
            writer.writerow([tick, *rows[-1]])
        print("Slot 9, mean on minus off, clip %", np.mean(rows, axis=0).round(3))
    with (out / "shadow.csv").open("w", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow("route tick area40 area8 peak".split())
        for route, ticks in (("6lightdist", range(35, 222, 3)), ("9lightseam", range(35, 155, 2))):
            areas = []
            for tick in ticks:
                shade = luma(out / (route + "nolamp"), tick) - luma(out / route, tick)
                interior = shade[110:540, 100:1140]
                areas.append(int((interior > 40).sum()))
                writer.writerow([route, tick, areas[-1], int((interior > 8).sum()), int(interior.max())])
            print(route, "area range", min(areas), max(areas))
            if route == "6lightdist":
                assert areas[0] > areas[ticks.index(59)] > areas[ticks.index(119)] > 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", default="vulkan")
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--recheck", action="store_true")
    args = parser.parse_args()
    args.scale = 3
    if not args.recheck:
        args.exe, args.cue = args.exe.resolve(strict=True), args.cue.resolve(strict=True)
        args.states = args.states.resolve(strict=True)
        for slot, expected in ((6, 146830), (8, 140686), (9, 129263)):
            data = (args.states / f"slot-{slot:02}.state").read_bytes()
            start = data.rfind(b"HOST")
            if start < 0 or struct.unpack_from("<q", data, start + 4)[0] != expected:
                parser.error(f"Slot {slot} requires the fixture at tick {expected}")
        args.out.mkdir()
        with ThreadPoolExecutor(max_workers=args.jobs) as pool:
            list(pool.map(lambda spec: capture(args, spec), specs()))
    analyse(args.out)


if __name__ == "__main__":
    main()
