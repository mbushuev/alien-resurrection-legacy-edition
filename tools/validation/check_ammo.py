"""Audit magazine and reserve consumption with each weapon's own animation loaded."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
from pathlib import Path
import subprocess

from check_combat import CLIPS, START, check_clocks, equip, require
from check_motion import records
from weapon_routes import GUN_ROUTES, LOADOUT, pulses


def check_beam(work):
    # On a steady held shot the game alternates bright and dim beam
    # frames. Neither should disappear between damage pulses.
    from PIL import Image

    def red(t):
        with Image.open(work/f"{t}.png") as img:
            require(img.size == (640, 480), "2x 4:3 required")
            region = img.convert("RGB").crop((320, 254, 380, 314))
            pixels = region.get_flattened_data() if hasattr(region, "get_flattened_data") else region.getdata()
            return sum(r > 18 and r-g > 12 and r-b > 10 for r, g, b in pixels)

    idle = red(2220)
    active = [red(t) for t in range(2229, 2241)]
    require(idle < 50 and min(active) > 250, f"missing beam {idle} {active}")
    print("Laser beam pixels", idle, *active, flush=True)


def run(args, label, mode):
    slot = int(label[-1])
    section, at = LOADOUT[slot]
    work = args.out / (label+"-"+mode)
    work.mkdir()
    start = [s.replace(":807:", f":{section:x}:") for s in START]
    gear = equip(slot)
    if slot == 5:
        gear = gear[:-2]  # L06S07 selects the launcher without L1.
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", "legacy",
           "--skip-intro", "--trace-game", "--trace-av", "--show-fps", "--frames", "3000", *start, *gear]
    for offset, length in pulses(label == "tap6"):
        cmd += ["--press", f"{2220+offset}:r1:{length}"]
    if mode == "beam":
        cmd += ["--renderer", "hw", "--gpu-driver", "vulkan", "--scale", "2", "--aspect", "4:3"]
        for t in (2220, *range(2229, 2241)):
            cmd += ["--shot", f"{t}:{t}.png"]
    if mode == "stock":
        cmd += ["--original-rate"]
    if mode == "state":
        cmd += ["--save-state", "2340:f.state", "--load-state", "2460:f.state"]
    path = work / "run.log"
    with path.open("xb") as f:
        subprocess.run(cmd, cwd=work, stdout=f, stderr=subprocess.STDOUT, check=True, timeout=300)
    lines = path.read_text(errors="replace").splitlines()
    check_clocks(work.name, records(lines, "av"), 3000)
    game = records(lines, "game")
    arms = records(lines, "arms")
    if mode == "state":
        replay = [r for r in arms if 2341 <= r[0] <= 2460]
        require(len(replay) == 240 and replay[:120] == replay[120:], "laser state replay")
        arms = list(dict.fromkeys(arms))
    ticks = {r[0]: r[5] for r in game}
    require(game[2209][6:8] == (section % 256, section // 256) and
            abs(ticks[2220]-(at+370)) <= 4, work.name+" wrong level or input time")
    observed = [r for r in arms if r[0] >= 2210]
    require([r[0] for r in observed] == list(range(2210, 3001)), work.name+" incomplete")
    if slot == 6:
        require(any(r[4] == 5 for r in observed), work.name+" no sustained laser action")
    if mode == "beam":
        check_beam(work)
    return measure(label, mode, [(ticks[r[0]], *r[1:]) for r in observed])


def reference(args, label):
    path = args.duck / (label+".log")
    lines = path.read_text(errors="replace").splitlines()
    at = LOADOUT[int(label[-1])][1]
    samples = [r for r in records(lines, "arms") if r[0] >= at+350]
    end = at + (600 if label == "gun5" else 800)
    require(samples and samples[0][0] < at+370 and samples[-1][0] > end, label+" short reference")
    return measure(label, "DuckStation", samples)


def measure(label, mode, samples):
    slot = int(label[-1])
    name = label+"-"+mode
    initial = CLIPS[slot], 100 if slot else -1
    require(all(r[1] == 48+slot and 0 <= r[2] <= CLIPS[slot] for r in samples), name+" selection")
    require(samples[0][2] == initial[0] and (samples[0][3] == 65535 if not slot and mode == "DuckStation"
            else samples[0][3] == initial[1]), name+" initial inventory")
    # Use the size of each debit. An external sample may span multiple updates.
    spent = [(y[0], x[2]-y[2], y[2]) for x, y in zip(samples, samples[1:]) if x[2] > y[2]]
    reloads = [(y[0], y[2], y[3]) for x, y in zip(samples, samples[1:]) if x[2] < y[2]]
    total = sum(d for _, d, _ in spent)
    require(spent, name+" no charge")
    if slot:
        require(sum(samples[-1][2:4])+total == sum(initial), name+" lost or created ammo")
    else:
        require(all(r[3] == samples[0][3] for r in samples), name+" pistol reserve")
    empty = [t for t, _, value in spent if not value]
    if slot == 6 and mode != "DuckStation":
        require(all(b[0]-a[0] >= 2 for a, b in zip(spent, spent[1:])), name+" double debit")
        if label == "gun6":
            require(total == 140 and [v for _, v, _ in reloads] == [40, 40, 20], name+" reloads")
            require(len(empty) == 4 and empty[0]-spent[0][0] == 78, name+" first clip")
        else:
            require(total == 40 and len(reloads) == 1, name+" pulse train")
            require(samples[-1][4] == 1 and not (samples[-1][6] & 1), name+" stuck trigger")
    return [label, mode, total, spent[0][0], spent[-1][0], empty[0] if empty else "",
            len(reloads), reloads[0][0] if reloads else "", samples[-1][2], samples[-1][3] if slot else -1]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--jobs", type=int, choices=range(1, 5), default=2)
    parser.add_argument("--duck", type=Path, help="directory with duck_encounters.py gun0..gun7 and tap6 logs")
    parser.add_argument("--laser-only", action="store_true")
    parser.add_argument("--beam", action="store_true", help="also check Vulkan 2x laser visibility with Pillow")
    args = parser.parse_args()
    args.exe, args.cue = args.exe.resolve(strict=True), args.cue.resolve(strict=True)
    args.out.mkdir()
    labels = ("gun6", "tap6") if args.laser_only else GUN_ROUTES
    tests = [(label, mode) for label in labels for mode in ("stock", "legacy")] + [("gun6", "state")]
    if args.beam:
        tests.append(("gun6", "beam"))
    with (args.out/"ammo.csv").open("x", newline="") as f, ThreadPoolExecutor(args.jobs) as pool:
        w = csv.writer(f, lineterminator="\n")
        w.writerow("case mode units first_loss last_loss first_empty reloads first_reload magazine reserve".split())
        for row in pool.map(lambda case: run(args, *case), tests):
            w.writerow(row)
            print(*row, flush=True)
            f.flush()
        if args.duck:
            for label in labels:
                row = reference(args, label)
                w.writerow(row)
                print(*row, flush=True)


if __name__ == "__main__":
    main()
