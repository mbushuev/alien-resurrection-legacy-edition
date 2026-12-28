"""Exercise ordinary and subdivided coplanar room signs in a private slot 01."""
import argparse
import struct
from pathlib import Path
from check_light_walk import capture, TORCH


def routes():
    view = ["--mouse", "+20:18:0:-7"]
    sweep = ["--mouse", "+45:300:12:0"]
    step = ["--mouse", "+45:225:12:0", "--stick", "+283:44:128:0:128:128",
            "--stick", "+331:54:128:255:128:128", "--mouse", "+299:18:-4:0",
            "--mouse", "+340:21:4:0"]
    for name, ticks, moves in [("pan", range(222, 326, 2), sweep),
                               ("walk", range(279, 386, 2), step)]:
        for lamp in (False, True):
            flags = ["--path-tracing", "--path-shadows"] + (TORCH if lamp else [])
            yield (name + ("Light" if lamp else ""), 1, ticks[-1] + 3, ticks, flags + view + moves)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", default="vulkan")
    args = parser.parse_args()
    args.scale = 3
    for key in ("exe", "cue", "states"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    data = (args.states / "slot-01.state").read_bytes()
    marker = data.rfind(b"HOST")
    if marker < 0 or struct.unpack_from("<q", data, marker + 4)[0] != 204053:
        parser.error("Expected the room signs state at tick 204053")
    args.out.mkdir()
    for spec in routes():
        capture(args, spec)
