"""Exercise the SLUS-00633 room and door in private headless runs. No disc data in the CSV."""
import argparse
import csv
from pathlib import Path
import re
import subprocess
import time

HZ = 33868800 / 566107
FRAMES = 3950


def duck_interval(path):
    t = None
    with path.open(encoding="utf-8", errors="replace") as log:
        for line in log:
            if "D/CDROM: Play " in line and t is None:
                t = float(line[1:line.index("]")])
            if t is not None and re.search(r"D/CDROM: ReadN\s+09:07:39", line):
                return float(line[1:line.index("]")]) - t
    raise ValueError("Missing menu Play or door ReadN in DuckStation log")


def capture(args, name, flags):
    work = args.work / name
    work.mkdir()
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", "legacy",
           "--renderer", "hw", "--gpu-driver", "vulkan", "--skip-intro", "--trace-game", "--trace-av", "--trace-cd",
           "--show-fps", "--frames", str(FRAMES), "--press", "865:cross:8", "--press", "2690:r1:24",
           "--stick", "2810:120:128:0:128:128", "--press", "2989:up:120",
           "--stick", "3130:240:128:0:128:128", "--shot", "2800:room.png", "--shot", "3220:door.png",
           "--shot", "3440:stop.png", *flags]
    start = time.monotonic()
    with (work / "run.log").open("xb") as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=300)
    seconds = time.monotonic()-start
    lines = (work / "run.log").read_text(errors="replace").splitlines()
    if not any("hardware renderer" in line and "vulkan" in line.lower() for line in lines):
        raise ValueError("Expected the Vulkan hardware path")
    if not any(f"reached frame limit {FRAMES}" in line for line in lines):
        raise ValueError("Incomplete run")

    def series(topic):
        rows = [list(map(int, x.split("] ")[1].split())) for x in lines if x.startswith("[I "+topic+" ")]
        if [r[0] for r in rows] != list(range(1, FRAMES+1)):
            raise ValueError(f"{name} incomplete {topic}")
        return {r[0]: r for r in rows}

    game, av = series("game"), series("av")
    drive = [x.split("] ")[1].split() for x in lines if x.startswith("[I drive]")]
    play = next(int(i) for i, op, *_ in drive if op == "03")
    door = next(int(i) for i, op, _, lba, *_ in drive if op == "06" and lba == "40914")
    change = next((f for f, r in game.items() if r[1] < 32), 0)
    # Steady walking avoids input polling boundaries and the acceleration ramp.
    run = game[2910][11]-game[2830][11]
    # The SPU hands off batches of 32 frames (spu.c). Bound the error
    # at every VBlank, including both ends of the movement window.
    # When both deadlines match, VBlank runs before the pending SPU batch.
    lag = [f*566107/768 - a[2] for f, a in av.items()]
    if min(lag) < 0 or max(lag) > 32:
        raise ValueError(f"{name} SPU clock outside a batch: {min(lag)}..{max(lag)}")
    return dict(mode=name, wall_s=round(seconds, 3), play=play, read_n=door,
                door_s=round((door-play)/HZ, 6), boost_at=change,
                menu_flips=av[860][1]-av[740][1], flips=av[3000][1]-av[2600][1],
                updates=game[3000][4]-game[2600][4], steady_x=run,
                travel_x=game[2980][11]-game[2800][11], stop_x=game[3440][11],
                hp=game[3440][9], breath=game[3440][10],
                samples=av[3000][2]-av[2600][2], max_lag=round(max(lag), 4), dropped=av[FRAMES][4])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("cue", type=Path)
    parser.add_argument("work", type=Path)
    parser.add_argument("--duck", type=Path, help="capture_duck.py --gpu portable log")
    args = parser.parse_args()
    args.exe, args.cue = args.exe.resolve(strict=True), args.cue.resolve(strict=True)
    ref = duck_interval(args.duck) if args.duck else None
    args.work.mkdir(parents=True, exist_ok=False)
    runs = []
    with (args.work / "results.csv").open("x", newline="") as out:
        for name, flags in (("original", ["--original-rate"]), ("legacy", []),
                            ("balance", ["--legacy-balance"])):
            result = capture(args, name, flags)
            if ref is not None:
                result["duck_s"] = round(ref, 6)
                result["delta_s"] = round(result["door_s"]-ref, 6)
            if not runs:
                writer = csv.DictWriter(out, fieldnames=list(result), lineterminator="\n")
                writer.writeheader()
            runs.append(result)
            writer.writerow(result)
            out.flush()
            print(result, flush=True)
    base = runs[0]
    if base["boost_at"] or base["steady_x"] <= 0 or base["flips"] != 200:
        raise ValueError("Unexpected original-rate route")
    for row in runs:
        if row["menu_flips"] != base["menu_flips"] or row["updates"] != row["flips"]:
            raise ValueError("Menu or game cadence changed")
        if row["dropped"] or row["hp"] != 1024 or row["breath"] != 2047:
            raise ValueError("Mixer or player mismatch")
        if ref and abs(row["delta_s"]) > .15:
            raise ValueError("Door drift over 150 ms")
    for row in runs[1:]:
        if not (1500 <= row["boost_at"] < 1600 and row["flips"] == 400):
            raise ValueError("Expected gameplay-only 60 Hz")
        if abs(row["steady_x"]/base["steady_x"]-1) > .001 or abs(row["travel_x"]/base["travel_x"]-1) > .015:
            raise ValueError("Unexpected movement speed")


if __name__ == "__main__":
    main()
