"""Check US campaign handoffs using --trace-hud-layout logs.

Use --commands to list reproducible offscreen scenarios. Run each from an
isolated save directory with --disc <US disc> --save-dir . and send stderr
to <scenario>.log. Use --check NAME LOG to verify a log, including .gz.
Only test RAM in the running guest is patched.
"""

import argparse
import gzip
import re
from pathlib import Path

COMMON = ("--profile modern --renderer hw --gpu-driver vulkan --loc ru --headless "
          "--trace-hud-layout --scale 2 --msaa 4 --ray-tracing --path-tracing "
          "--path-shadows --dynamic-shadows --texture-filter mmpx4 --output sdr")
INFECTION = "--skip-intro --press 865:cross:8 --poke 874:a4612:408:2 --poke 874:96bbe:408:2"
CASES = {
    "hold": ("21:9", 2885, INFECTION + " --press 2330:menu_enter:336 --press 2330:cross:336 --press 2760:cross:9"),
    "idle": ("16:9", 2840, INFECTION),
    "classic": ("4:3", 2810, INFECTION + " --rt-backend software"),
    "door": ("16:10", 3330, "--skip-intro --press 865:cross:8 --press 1920:cross:6 --press 3200:cross:6 --poke 874:a4612:909:2 --poke 874:96bbe:909:2"),
    "ending": ("21:9", 5160, "--skip-intro --press 865:cross:8 --press 1920:cross:6 --poke 874:a4612:101:2 --poke 874:96bbe:101:2 --poke 3800:a4610:0:2 --poke 3800:a4630:3:4 --poke 3800:a45d6:1000:2 --press 4800:cross:6"),
}


def require(ok, why):
    if not ok:
        raise ValueError(why)


def check(name, path):
    aspect, stop, _ = CASES[name]
    w, h = map(int, aspect.split(":"))
    target = round(1000 * w / h)
    wide = int(w * 3 > h * 4)
    first = 3750 if name == "ending" else 1600
    data = {k: {} for k in ("scene", "input", "view", "hud")}
    with (gzip.open if path.suffix == ".gz" else open)(path, "rt", encoding="utf-8", errors="replace") as log:
        for line in log:
            match = re.match(r"\[I (scene|input|view|hud) *\] (\d+) (.*)", line)
            if match and first <= int(match[2]) <= stop:
                data[match[1]][int(match[2])] = match[3].split()
    for key, rows in data.items():
        # The frame limit exits before polling the next input sample.
        require(len(rows) == stop - first + (key != "input"), f"{name}: incomplete {key} trace")
    count = 0
    for tick, fields in data["view"].items():
        active, _, aspect_milli, width, height, rgb24, movie = map(int, fields)
        require(aspect_milli == target, f"aspect at {tick}")
        if (width, height, rgb24, movie) == (368, 240, 0, 0):
            require(active == wide, f"unexpected viewport at {tick}")
            count += 1
    require(count > 400, "no campaign scanout")
    require(data["scene"][stop][7] == "1", "control did not return")
    if name in ("hold", "idle", "classic"):
        require(data["hud"][stop][1:3] == ["8", "4"], "wrong infection fixture")
        controls = data["input"]
        poses = {v[2] for v in controls.values()}
        require({"6", "9"} <= poses, "attachment missing")
        until = 2760 if name == "hold" else stop
        for tick in range(2330, until):
            keys, _, pose = controls[tick]
            require(not (int(keys, 16) & 0x4000), f"cross leaked at {tick}")
            require(pose not in ("1", "5"), f"uncommanded crouch at {tick}")
        require(controls[until - 1][2] == "0", "not standing on return")
        if name == "hold":
            require(int(controls[2760][0], 16) & 0x4000 and controls[stop - 1][2] == "1",
                    "new crouch ignored")
        print(name, count, "world fields, input OK")
    else:
        start_section, end_section = (("9 9", "9 1") if name == "door" else ("1 1", "2 1"))
        for tick, expected in ((first, start_section), (stop, end_section)):
            require(data["hud"][tick][1:3] == expected.split(), f"wrong section at {tick}")
        phases = [fields[0] for fields in data["scene"].values()]
        require([k for i, k in enumerate(phases) if not i or k != phases[i-1]] == ["2", "0", "1", "2"],
                "invalid guest handoff")
        require(any(v[0] == "0" and v[3] == "512" for v in data["view"].values()), "no loading page")
        print(name, count, "world fields, loading", phases.count("1"), "fields")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--commands", action="store_true")
    mode.add_argument("--check", nargs=2, metavar=("NAME", "LOG"))
    args = parser.parse_args()
    if args.commands:
        for key, (ratio, frames, extra) in CASES.items():
            print(key, COMMON, "--aspect", ratio, "--frames", frames, extra)
    else:
        check(args.check[0], Path(args.check[1]))
