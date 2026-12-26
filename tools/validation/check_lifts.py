"""Exercise the SLUS-00633 two-stop lift, repeated use and mid-trip restore."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess


def require(ok, msg):
    if not ok:
        raise ValueError(msg)


def run(args, room, mode):
    name = f"room{room}-{mode}"
    folder = args.out / name
    folder.mkdir()
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", "legacy",
           "--skip-intro", "--trace-actors", "--trace-av", "--show-fps", "--frames", "3200",
           "--press", "865:cross:8", "--press", "2460:r2:6", "--press", "2610:r2:6",
           "--press", "2770:r2:8", "--stick", "3080:90:128:255:128:128"]
    if mode == "reload":
        # A private build switches engines at gameplay entry. Restore
        # only after the same engine and VSync call stack are active.
        cmd += ["--poke", "874:a4612:203:2", "--poke", "874:96bbe:203:2",
                "--press", "1920:cross:6", "--load-state",
                "2000:" + str(args.out / f"room{room}-legacy/trip.state")]
    else:
        # Put the player inside the cabin facing the switch. The stock
        # interaction, doors, timer, transfer and exit run normally.
        cmd += ["--poke", "874:a4612:203:2", "--poke", "874:96bbe:203:2",
                "--press", "1920:cross:6", "--press", "2180:r2:6"]
        for addr, value, size in [(0x10d508, 363 << 12, 4), (0x10d50c, (528 if room == 19 else 49) << 12, 4),
                                  (0x10d510, 3607 << 12, 4), (0x10d516, 3072, 2), (0x10d61e, room, 2)]:
            cmd += ["--poke", f"2100:{addr:x}:{value:x}:{size}"]
        if mode == "stock":
            cmd.append("--original-rate")
        else:
            cmd += ["--save-state", "2340:trip.state"]
    path = folder / "run.log"
    with path.open("xb") as log:
        subprocess.run(cmd, cwd=folder, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=300)
    lines = path.read_text(errors="replace").splitlines()

    def records(tag):
        return [tuple(map(int, line.split("] ")[1].split())) for line in lines if line.startswith(f"[I {tag:5}] ")]

    game = {r[0]: r for r in records("game")}
    lifts = [r for r in records("lift") if r[0] >= 2150 and r[2] == 139 and r[3] == r[7]]
    if mode == "reload":
        require(any("[I state] loaded " in l for l in lines), name+" restore failed")
    require(3200 in game and game[3200][6:8] == (3, 2), name+" lost section")
    require((game[2600][1] == 32) == (mode == "stock"), name+" wrong CPU budget")
    stops = []
    for origin, start, end in [(room, 2180, 2610), (39-room, 2610, 3080)]:
        rows = [r for r in lifts if start <= r[0] < end]
        travel = [r[0] for r in rows if r[3:6] == (origin, 39-origin, 4) and r[8:10] == (1, 4)]
        landed = [r[0] for r in rows if r[3] == 39-origin and r[5] == 0 and r[8:10] == (0, 0)]
        require(travel and landed and max(travel) < min(landed), name+" incomplete lift transition")
        y = game[end-1][12] / 4096
        require(abs(y - (528 if origin == 20 else 50)) < 2, name+" floor mismatch")
        stops.append(min(landed))
    require(game[3200][9] > 0 and game[3200][11]-game[3080][11] > (64 << 12), name+" controls blocked")
    print(name, *stops, game[3200][11] / 4096, flush=True)
    return stops


def check(args, room):
    stock = run(args, room, "stock")
    legacy = run(args, room, "legacy")
    loaded = run(args, room, "reload")
    for a, b, c in zip(stock, legacy, loaded):
        require(abs(a-b) <= 6 and abs(c-b) <= 1, f"room {room} arrival drift {a} {b} {c}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("cue", type=Path)
    parser.add_argument("out", type=Path, help="new private directory for logs and save states")
    parser.add_argument("--jobs", type=int, choices=(1, 2), default=1)
    args = parser.parse_args()
    args.exe, args.cue, args.out = args.exe.resolve(), args.cue.resolve(), args.out.resolve()
    args.out.mkdir()
    with ThreadPoolExecutor(args.jobs) as pool:
        list(pool.map(lambda room: check(args, room), (19, 20)))


if __name__ == "__main__":
    main()
