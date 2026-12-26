"""Report first attack decisions, poses and HP losses from two live USA walks."""
import argparse
import csv
from pathlib import Path
import sys

from check_motion import records


def events(path, section):
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    game = [r for r in records(lines, "game") if r[6:9] == (7, section, 0x10d4d8)]
    if not game or game[0][5] > 1000 or game[-1][5] < 1300:
        raise ValueError(f"{path} does not cover the encounter")
    tick = {r[0]: r[5] for r in game}
    result = []
    previous = {}
    for r in records(lines, "mind"):
        if r[0] not in tick or tick[r[0]] > 1300:
            continue
        slot, kind = r[1:3]
        if (section, slot, kind) not in ((8, 29, 15), (8, 28, 15), (9, 6, 21), (9, 7, 21)):
            continue
        action = r[9] & 255 if kind == 15 else r[3]
        if action != previous.get(slot) and tick[r[0]] >= 1000:
            result.append((tick[r[0]], slot, "action", action))
        previous[slot] = action
    pose = None
    if section == 8:
        for r in records(lines, "actor"):
            if r[0] in tick and r[1:3] == (29, 15):
                if 1060 <= tick[r[0]] <= 1250 and r[15] == 6 and pose != 6:
                    result.append((tick[r[0]], 29, "pose", 6))
                pose = r[15]
    losses = [(b[5], "player", "loss", a[9]-b[9]) for a, b in zip(game, game[1:])
              if b[5] >= 1000 and a[9] > b[9]]
    if not result or not losses:
        raise ValueError(f"Missing actors or hits in {path}")
    return sorted(result + losses[:4], key=lambda row: row[0])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("duck", type=Path, help="duck_encounters.py output for 78 79")
    parser.add_argument("motion", type=Path, help="check_motion.py output")
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["engine", "section", "tick", "slot", "event", "value"])
    for section in (8, 9):
        for engine, path in (("DuckStation", args.duck / f"7{section}.log"),
                             ("Legacy", args.motion / f"L7S{section}-legacy" / "run.log")):
            for row in events(path, section):
                writer.writerow([engine, f"7.{section}", *row])


if __name__ == "__main__":
    main()
