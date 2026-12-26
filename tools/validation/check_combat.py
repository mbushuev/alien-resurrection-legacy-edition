"""Private SLUS-00633 combat fixtures. All test inputs are local to the child process."""
import argparse
import csv
from pathlib import Path
import struct
import subprocess

CLIPS = (12, 4, 60, 100, 100, 6, 40, 4)
DROPS = (20, 12, 71, 200, 23, 17, 23, 14)
START = ["--press", "865:cross:8", "--poke", "874:a4612:807:2", "--poke", "874:96bbe:807:2"]
HOLD = ["--press", "2220:r1:632", "--press", "2900:r2:6"]


def require(condition, name):
    if not condition:
        raise ValueError(name)


def run(args, name, frames, options):
    work = args.out / name
    work.mkdir()
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", "legacy",
           "--skip-intro", "--trace-game", "--trace-av", "--trace-cd", "--show-fps",
           "--frames", str(frames), *START, *options]
    with (work / "run.log").open("xb") as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=240)
    lines = (work / "run.log").read_text(errors="replace").splitlines()
    require(any(f"reached frame limit {frames}" in x for x in lines), name+" incomplete")

    def rows(tag):
        return [tuple(map(int, x.split("] ")[1].split())) for x in lines if x.startswith("[I "+tag+" ")]

    game = rows("game")
    require(any(r[0] == 2210 and r[6:8] == (7, 8) and r[9] == 4096 for r in game), name+" start")
    arms = [r for r in rows("arms") if r[0] >= 2210]
    require(arms and arms[-1][0] == frames, name+" inventory")
    return arms


def equip(slot):
    if slot == 0:
        return []
    flags = 0x10000101 | (0x101 << slot)
    return ["--poke", f"1850:11bcbc:{flags:x}", "--poke", f"1850:{0x11bcc4+2*slot:x}:{CLIPS[slot]:x}:2",
            "--poke", f"1850:{0x11bcd4+2*slot:x}:64:2", "--press", "1900:l1:6"]


def weapon(args, slot, kind):
    name = f"weapon{slot}-{kind}"
    flags = list(HOLD)
    if kind == "release":
        flags = ["--press", "2220:r1:89", "--press", "2420:r1:90", "--press", "2620:r1:15",
                 "--press", "2900:r2:6"]
    if kind == "state":
        flags += ["--save-state", "2340:f.state", "--load-state", "2460:f.state"]
    if kind == "stock":
        flags += ["--original-rate"]
    a = run(args, name, 3360, equip(slot)+flags)
    if kind == "state":
        repeats = [r for r in a if 2341 <= r[0] <= 2460]
        require(len(repeats) == 240 and repeats[:120] == repeats[120:], name+" replay")
        a = list(dict.fromkeys(a))
    require([r[0] for r in a] == list(range(2210, 3361)), name+" missing frames")
    require(all(r[1] == 48+slot and 0 <= r[2] <= CLIPS[slot] for r in a), name+" weapon")
    require(a[0][2:4] == (CLIPS[slot], 100 if slot else -1), name+" initial ammo")
    spent = [y[0] for x, y in zip(a, a[1:]) if x[2] > y[2]]
    reloads = [y[0] for x, y in zip(a, a[1:]) if x[2] < y[2]]
    require(spent and reloads, name+" no firing or reload")
    if slot:
        require(all(r[3] >= 0 for r in a) and sum(a[-1][2:4])+len(spent) == CLIPS[slot]+100,
                name+" ammo conservation")
    else:
        require(all(r[3] == -1 for r in a), name+" pistol reserve")
    if kind in ("legacy", "state"):
        require(len(spent) == DROPS[slot], name+" shot count")
    if slot == 3 and kind != "stock":
        gaps = [y-x for x, y in zip(spent, spent[1:])]
        require(min(gaps) == 2, name+" double charge")
        if kind == "release":
            require(all(any(r[0] == t and r[4] == 1 and not (r[6] & 1) for r in a)
                        for t in (2311, 2512, 2637)), name+" trigger stuck")
        else:
            require(gaps.count(2) == 198 and len(reloads) == 1, name+" fuel rate")
    return [name, len(spent), spent[0], spent[-1], len(reloads), reloads[0], *a[-1][2:4]]


def wave(args, mode):
    # Force both scripted gates open in RAM. The last case starts after five spawns.
    name = "wave-"+mode
    flags = ["--poke", "2220:116464:c:1", "--dump-ram", "3010:mid.bin", "--dump-ram", "4100:end.bin"]
    if mode != "stock":
        flags += ["--legacy-balance"]
    for tpl in (0x1ccca4, 0x1ccce0):
        flags += ["--poke", f"2200:{tpl+54:x}:ffff:2"]
        if mode == "last":
            flags += ["--poke", f"2200:{tpl+46:x}:fffa:2"]
    arms = run(args, name, 4150, flags)
    peak = max(r[8] for r in arms)
    require(peak == {"stock": 10, "balance": 4, "last": 2}[mode], name+" live enemies")
    for f in ("mid.bin", "end.bin"):
        ram = (args.out / name / f).read_bytes()
        left = [struct.unpack_from("<H", ram, t+46)[0] for t in (0x1ccca4, 0x1ccce0)]
        require((left == [0, 0]) if mode == "last" else sum(65535-n for n in left) == peak,
                name+" remaining spawns")
    print(name, "peak", peak, "remaining", left, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("cue", type=Path)
    parser.add_argument("out", type=Path, help="new private directory for logs, state and RAM snapshots")
    parser.add_argument("--stock", action="store_true", help="also measure original-rate weapon controls")
    args = parser.parse_args()
    args.exe = args.exe.resolve(strict=True)
    args.cue = args.cue.resolve(strict=True)
    args.out.mkdir()
    cases = [(i, "legacy") for i in range(8)] + [(3, "release"), (3, "state")]
    if args.stock:
        cases += [(i, "stock") for i in range(8)]
    with (args.out / "combat.csv").open("x", newline="") as out:
        writer = csv.writer(out)
        writer.writerow(["case", "debits", "first", "last", "reloads", "first_reload", "clip", "reserve"])
        for slot, kind in cases:
            row = weapon(args, slot, kind)
            writer.writerow(row)
            out.flush()
            print(*row, flush=True)
    for mode in ("stock", "balance", "last"):
        wave(args, mode)


if __name__ == "__main__":
    main()
