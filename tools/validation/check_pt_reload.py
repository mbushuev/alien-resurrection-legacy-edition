"""Check the first traced display after a restore across separate GPU sessions."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
import hashlib
from pathlib import Path
import struct
from types import SimpleNamespace
import numpy as np
from PIL import Image

from check_frame_time import launch


def capture(args, n):
    path = args.out / str(n)
    state = args.states / "slot-02.state"
    buf = state.read_bytes()
    marker = buf.rfind(b"HOST")
    assert marker >= 0 and buf[marker+12:marker+16] == b"TIME"
    start, = struct.unpack_from("<q", buf, marker+4)
    if start != 181333:
        raise ValueError("Expected the doorway save in slot 2")
    cfg = SimpleNamespace(exe=args.exe, cue=args.cue, state=state, out=path,
                          textures=args.exe.parent / "textures", window=False, modern=True,
                          torch=True, full_depth=True, path_tracing=True, driver=args.driver)
    opts = ["--load-state", f"800:{state}", "--trace-lighting", "--frames", str(start+20)]
    for tick in args.ticks:
        opts += ["--shot", f"{start+tick}:{tick}.png"]
    logs = launch(cfg, opts)
    assert any("[I path ] section 0203 " in line for line in logs)
    assert any("[I settle]" in line for line in logs)
    rows = []
    for tick in args.ticks:
        png = path / f"{tick}.png"
        with Image.open(png) as im:
            assert im.size == (2133, 1200)
            pixels = np.asarray(im.convert("RGB"))
        rows.append((n, tick, hashlib.sha256(pixels.tobytes()).hexdigest(),
                     round(pixels.mean(), 5), (pixels.max(axis=2) == 0).sum()))
    return rows


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        p.add_argument(key, type=Path)
    p.add_argument("--driver", default="vulkan")
    p.add_argument("--runs", type=int, default=8)
    p.add_argument("--jobs", type=int, default=2)
    p.add_argument("--ticks", nargs="+", type=int, default=[15, 16, 17])
    a = p.parse_args()
    for key in ("exe", "cue", "states"):
        setattr(a, key, getattr(a, key).resolve(strict=True))
    assert a.runs >= 2 and all(0 < t < 20 for t in a.ticks)
    a.out.mkdir()
    with ThreadPoolExecutor(max_workers=a.jobs) as pool:
        tests = list(pool.map(lambda n: capture(a, n), range(a.runs)))
    with (a.out / "reload.csv").open("x", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow("run tick sha256_rgb mean black_pixels".split())
        for test in tests:
            writer.writerows(test)
    for i, t in enumerate(a.ticks):
        hashes = {r[i][2] for r in tests}
        print(t, len(hashes), "distinct frames across", len(tests), "restores")
        assert len(hashes) == 1, (t, hashes)
