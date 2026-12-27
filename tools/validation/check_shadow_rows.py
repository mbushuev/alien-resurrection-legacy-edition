"""Private NTSC-U, 5x Vulkan. Isolate horizontal shadow acne during a mouse sweep."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import struct

import numpy as np
from PIL import Image

from check_frame_time import launch

TICKS = (15, 30, 48, 62, 73, 84, 108, 124, 143, 156, 179, 192)


def run(args, spec):
    slot, mode = spec
    state = args.states / f"slot-{slot:02}.state"
    data = state.read_bytes()
    marker = data.rfind(b"HOST")
    start, = struct.unpack_from("<q", data, marker+4)
    if marker < 0 or start != {2: 181333, 8: 107583}[slot]:
        raise ValueError(f"Wrong private snapshot for slot {slot}")
    opts = ["--load-state", f"800:{state}", "--trace-lighting"]
    for tick, duration, dx, dy in [(21,48,6,2), (69,52,-6,-3), (121,28,0,4), (149,44,0,-4)]:
        opts += ["--mouse", f"{start+tick}:{duration}:{dx}:{dy}"]
    for tick in TICKS:
        opts += ["--shot", f"{start+tick}:{tick}.png"]
    opts += ["--frames", str(start+196)]
    if mode.startswith("local"):
        opts += ["--no-path-tracing", "--ray-tracing"]
    if mode.endswith("off"):
        opts += ["--no-room-shadows", "--no-flashlight-shadows"]
    job = argparse.Namespace(window=False, exe=args.exe, cue=args.cue, textures=args.exe.parent/"textures",
                             out=args.out/(mode+str(slot)), state=state, modern=True, torch=True,
                             full_depth=True, path_tracing=True, driver=args.driver)
    lines = launch(job, opts)
    assert any("GPU device: "+args.driver in line for line in lines)
    assert any("[I path ] section " in line and " rooms " in line for line in lines) == mode.startswith("pt")


def gray(p):
    with Image.open(p) as im:
        assert im.size == (2133, 1200)
        return np.asarray(im.convert("L"), np.float32)


def measure(root, mode, control):
    with (root/f"{mode}-bands.csv").open("x", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow("mode slot tick rms peak rows_gt2 period10".split())
        for slot in (2, 8):
            values = []
            for tick in TICKS:
                delta = gray(root/f"{mode}{slot}/{tick}.png") - gray(root/f"{control}{slot}/{tick}.png")
                # Median across 1000 columns rejects real small occluders.
                # 360 -> 480 receiver taps have a 3-row phase, corresponding
                # to 10 output rows in the 5x capture. Only sample the deck.
                row = np.median(delta[:, 430:1430], axis=1)
                high = (row[4:-4] - (row[8:]+row[:-8])*0.5)[700:1150]
                result = [np.std(high), np.max(abs(high)), np.count_nonzero(abs(high)>2),
                          2*abs(np.fft.rfft(high)[45])/len(high)]
                writer.writerow([mode, slot, tick, *result])
                values.append(result)
            v = np.asarray(values)
            print(mode, slot, "rms, peak, rows, period10", v[:, 0].mean(), v[:, 1].max(),
                  v[:, 2].sum(), v[:, 3].max(), flush=True)
            assert v[:, 3].max() < 0.20 and v[:, 2].sum() < 40, (mode, slot)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument("--"+key, type=Path, required=True)
    parser.add_argument("--driver", default="vulkan")
    args = parser.parse_args()
    for key in ("exe", "cue", "states"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.out.mkdir()
    specs = [(slot, mode) for mode in ("pt", "ptoff", "local", "localoff") for slot in (2, 8)]
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda spec: run(args, spec), specs))
    measure(args.out, "pt", "ptoff")
    measure(args.out, "local", "localoff")
