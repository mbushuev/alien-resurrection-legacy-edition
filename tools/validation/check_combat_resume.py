"""Check a private USA game's F5/F9 across gameplay, menu and interpreter."""
import argparse
from pathlib import Path
import struct
import subprocess

from check_motion import records, require


def walk(exe, cue, work, load_at=None, state="quick.state", stop=2570):
    work.mkdir()
    cmd = [exe, "--disc", cue, "--headless", "--save-dir", ".", "--profile", "legacy",
           "--skip-intro", "--trace-actors", "--frames", str(stop), "--press", "865:cross:8",
           "--poke", "874:a4612:907:2", "--poke", "874:96bbe:907:2", "--press", "1920:cross:6",
           "--stick", "2300:1000:128:0:128:128"]
    if load_at:
        cmd += ["--load-state", f"{load_at}:../control/{state}"]
    else:
        cmd += ["--save-state", "2430:quick.state"]
    with (work / "run.log").open("xb") as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=300)
    lines = (work / "run.log").read_text(errors="replace").splitlines()
    event = "loaded" if load_at else "saved"
    require(any(line.startswith(f"[I state] {event} ") for line in lines), work.name+" state")
    result = {tag: [r for r in records(lines, tag) if r[0] > 2430] for tag in ("game", "actor", "mind")}
    require([r[0] for r in result["game"]] == list(range(2431, stop+1)), work.name+" continuity")
    require(all(r[6:8] == (7, 9) and r[8] == 0x10d4d8 for r in result["game"]), work.name+" player")
    require(any(r[1:3] == (7, 21) for r in result["mind"]), work.name+" warrior")
    require(result["actor"], work.name+" empty actor log")
    # CPU cycle scale may differ across execution engines.
    result["game"] = [r[:1] + r[2:] for r in result["game"]]
    return result


def legacy_header(path):
    # Old local builds listed saved return addresses plus incidental words
    # found in the outgoing argument area. Keep the payload and CRC intact.
    data = bytearray((path / "quick.state").read_bytes())
    require(struct.unpack_from("<I", data, 8) == (1,), "unexpected state format")
    ra, sp, count, vsync = struct.unpack_from("<4I", data, 64)
    require((ra, sp, count, vsync) == (0x80085fa0, 0x801fff28, 1, 0x82ad4), "expected USA compiled save")
    struct.pack_into("<I", data, 28, 0)
    frames = [(16, 0x80085834), (36, 0x80034c50), (56, 0x800843b4), (92, 0x8001fcc0)]
    struct.pack_into("<I", data, 72, len(frames))
    for i, (offset, addr) in enumerate(frames):
        struct.pack_into("<II", data, 76+8*i, sp+offset, addr)
    (path / "old.state").write_bytes(data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("private", "interpreted", "cue", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--through-attacks", action="store_true",
                        help="Include all three close-range decisions and the first two hits")
    args = parser.parse_args()
    stop = 2910 if args.through_attacks else 2570
    args.out.mkdir()
    local = args.private.resolve(strict=True)
    release = args.interpreted.resolve(strict=True)
    cue = args.cue.resolve(strict=True)
    control = walk(local, cue, args.out / "control", stop=stop)
    if args.through_attacks:
        # The game rows above omit cycle scale. Index 4 is the level clock.
        ticks = {r[0]: r[4] for r in control["game"]}
        actions = [(r[0], r[3]) for r in control["mind"] if r[1:3] == (7, 21)
                   and 1100 <= ticks.get(r[0], 0) <= 1300]
        starts = [(f, a) for (_, prev), (f, a) in zip(actions, actions[1:])
                  if prev != a and 9 <= a <= 15]
        require([a for f, a in starts[:3]] == [14, 14, 10], "missing third attack in control")
        third = starts[2][0]
        require(any(r[8] == 2130 for r in control["game"]), "missing second hit in control")
    legacy_header(args.out / "control")
    for name, exe, at, state in (("live", local, 2380, "quick.state"), ("menu", local, 800, "quick.state"),
                                 ("release", release, 800, "quick.state"), ("old-live", local, 2380, "old.state"),
                                 ("old-menu", local, 800, "old.state"), ("old-release", release, 800, "old.state")):
        result = walk(exe, cue, args.out / name, at, state, stop)
        for tag, rows in result.items():
            expected = control[tag]
            if args.through_attacks and exe == release and tag != "game":
                # All actors and RNG must match through the third decision.
                # Continue checking both warriors through the follow-through.
                # Report any later divergence in the rest of the room.
                def encounter(data):
                    for row in data:
                        if row[0] <= third:
                            yield row
                        elif row[1:3] in ((6, 21), (7, 21)):
                            # mind[8] is the shared random cursor, not AI state.
                            yield row[:8]+row[9:] if tag == "mind" else row
                require(list(encounter(rows)) == list(encounter(expected)),
                        f"{name} {tag} diverged during the encounter")
                if rows != expected:
                    difference = next((min(a[0], b[0]) for a, b in zip(rows, expected) if a != b),
                                      "length")
                    print(f"{name} {tag} post-decision divergence at {difference}", flush=True)
            else:
                require(rows == expected, f"{name} {tag} diverged after reload")
        print(name, {tag: len(rows) for tag, rows in result.items()}, flush=True)


if __name__ == "__main__":
    main()
