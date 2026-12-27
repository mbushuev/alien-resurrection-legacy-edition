"""Private NTSC-U Path Tracing controls. Supply copies of the Dec 28 saves."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import re

import numpy as np
from PIL import Image

from check_light_walk import capture


def frame(root, name, tick):
    with Image.open(root / name / f"{tick}.png") as im:
        return np.asarray(im.convert("RGB"), np.int16)


def index(root, name):
    lines = (root / name / "run.log").read_text(encoding="utf-8", errors="replace")
    matches = re.findall(r"\[I path \] section (\w+) rooms (\d+) faces (\d+) nodes (\d+)", lines)
    assert len(matches) == 1, (name, matches)
    local = re.search(r"\[I rays \] \d+ (\d+) (\d+)", lines)
    assert local and local[2] == "0", "Expected an empty history at restore"
    assert int(matches[0][2]) > int(local[1])
    return (*matches[0], local[1])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument("--"+key, type=Path, required=True)
    parser.add_argument("--driver", default="vulkan")
    parser.add_argument("--scale", type=int, default=3)
    parser.add_argument("--slots", type=int, nargs="+", default=range(10))
    args = parser.parse_args()
    for key in ("exe", "cue", "states"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.out.mkdir()
    specs = []
    for slot in args.slots:
        for name, options in (("pt", []), ("front", ["--no-path-rear"])):
            specs.append((name+str(slot), slot, 33, [9, 27], ["--path-tracing"]+options))
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda spec: capture(args, spec), specs))
    with (args.out / "rear.csv").open("x", newline="") as output:
        writer = csv.writer(output, lineterminator="\n")
        writer.writerow("slot tick section rooms faces nodes local pixels changed at_least_3 max".split())
        for slot in args.slots:
            pt, front = "pt"+str(slot), "front"+str(slot)
            for name in (pt, front):
                log = (args.out / name / "run.log").read_text(encoding="utf-8", errors="replace")
                if f"GPU device: {args.driver}" not in log:
                    raise ValueError(f"Wrong GPU backend for {name}")
            mesh = index(args.out, pt)
            assert index(args.out, front) == mesh
            for tick in (9, 27):
                diff = np.abs(frame(args.out, pt, tick)-frame(args.out, front, tick)).max(axis=2)
                writer.writerow([slot, tick, *mesh, diff.size, np.count_nonzero(diff),
                                 np.count_nonzero(diff >= 3), diff.max()])
                # Only this pose faces a reflective bulkhead at load.
                # Other views can legitimately have no rear contribution.
                if slot == 2 and tick == 27:
                    assert np.count_nonzero(diff >= 3) > diff.size * 0.003


if __name__ == "__main__":
    main()
