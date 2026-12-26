"""Private Legacy crouch regression from the USA 1.1 pre-explosion save (33431)."""
import argparse
from pathlib import Path
import subprocess

from check_combat import require


def walk(args, turning):
    work = args.out / ("turn" if turning else "forward")
    work.mkdir()
    cmd = [args.exe.resolve(), "--disc", args.cue.resolve(), "--headless", "--profile", "legacy",
           "--save-dir", ".", "--renderer", "hw", "--gpu-driver", "vulkan", "--aspect", "16:9",
           "--skip-intro", "--trace-game", "--trace-pgxp", "--frames", "33770",
           "--load-state", f"800:{args.state.resolve()}", "--press", "33445:cross:330",
           "--stick", "33495:230:128:0:128:128"]
    if turning:
        cmd.extend(["--mouse", "33555:42:4:0"])
    path = work / "run.log"
    with path.open("xb") as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=300)
    with path.open(errors="replace") as log:
        samples = [tuple(map(int, line.split("] ")[1].split())) for line in log if line.startswith("[I pose ")]
    samples = [r for r in samples if 33510 <= r[0] < 33720]
    require([r[0] for r in samples] == list(range(33510, 33720)), "incomplete crawl or wrong save")
    axes = list(zip(*(r[4:7] for r in samples)))
    steps = [[b-a for a, b in zip(axis, axis[1:])] for axis in axes]
    holds = steps[0].count(0)
    peak = max(abs(v) for axis in steps for v in axis) / 4096
    accel = max(abs(b-a) for axis in steps for a, b in zip(axis, axis[1:])) / 4096
    travel = [(max(a)-min(a)) / 4096 for a in axes]
    print(work.name, holds, round(peak, 3), round(accel, 3), [round(t, 2) for t in travel], flush=True)
    require(holds <= 2 and peak < 6 and accel < 4, "crawl pose snapped or stalled")
    require(all(abs(t-ref) < 4 for t, ref in zip(travel, (84, 45, 36))), "crawl amplitude changed")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "cue", "state", "out"):
        parser.add_argument(name, type=Path)
    args = parser.parse_args()
    args.out.mkdir()
    for turning in (False, True):
        walk(args, turning)


if __name__ == "__main__":
    main()
