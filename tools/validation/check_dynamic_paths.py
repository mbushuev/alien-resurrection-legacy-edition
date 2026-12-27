"""Private NTSC-U regression for cold dynamic mirror hits, no disk mutations."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import struct

import numpy as np

from check_light_walk import capture
from check_path_tracing import frame, index

CLASSES = {"actor": (11, 19), "door": (6, 245), "prop": (8, 140)}
TICKS = (9, 15, 27, 42)


def cases(states):
    # This control only makes sense in the known reflective doorway.
    data = (states / "slot-02.state").read_bytes()
    marker = data.rfind(b"HOST")
    base = data.find(b"MEM ") + 4
    if marker < 0 or base < 4 or struct.unpack_from("<q", data, marker+4)[0] != 181333:
        raise ValueError("Requires the private slot 2 doorway save at 181333")
    for kind, (slot, expected) in CLASSES.items():
        obj = 0x10d1d0 + 388*slot
        if not data[base+obj+384] or struct.unpack_from("<H", data, base+obj+322)[0] != expected:
            raise ValueError(f"Unexpected object {slot}")
        # In-memory translation only. Keep the guest's own animation,
        # mesh, textures, material, lighting, random sequence and camera.
        # Move the same object across the rear half-space at +18.
        opts = ["--path-tracing"]
        for tick, z in ((1, 2390), (18, 2150)):
            for axis, value in enumerate((5010, 492 if kind == "door" else 640, z)):
                opts += ["--poke", f"+{tick}:{obj+48+axis*4:x}:{value*4096:x}:4"]
        for no in (0, 1):
            flags = [f"--no-{kind}-rear"] if no else []
            yield kind+str(no), 2, 48, TICKS, opts+flags


def measure(root):
    with (root/"dynamic.csv").open("x", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow("kind tick changed at_least_3 peak left_quarter right_quarter".split())
        for kind in CLASSES:
            on, off = kind+"0", kind+"1"
            assert index(root, on) == index(root, off)
            old = []
            for tick in TICKS:
                delta = np.abs(frame(root, on, tick)-frame(root, off, tick)).max(axis=2)
                quarter = delta.shape[1]//4
                left = np.count_nonzero(delta[:, :quarter])
                right = np.count_nonzero(delta[:, -quarter:])
                writer.writerow([kind, tick, np.count_nonzero(delta), np.count_nonzero(delta >= 3),
                                 delta.max(), left, right])
                if tick < 18:
                    assert left > delta.size*0.001 and delta.max() >= 3, (kind, tick)
                    old.append(left)
                else:
                    # A different background or angle may be much dimmer.
                    # Never leave a second reflection at the previous site.
                    assert left < min(old)*0.1 and right > left, (kind, tick)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument("--"+key, type=Path, required=True)
    parser.add_argument("--driver", default="vulkan")
    parser.add_argument("--scale", type=int, default=3)
    args = parser.parse_args()
    for key in ("exe", "cue", "states"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.out.mkdir()
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda spec: capture(args, spec), cases(args.states)))
    measure(args.out)


if __name__ == "__main__":
    main()
