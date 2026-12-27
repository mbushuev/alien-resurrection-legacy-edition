"""Report first attack decisions, poses and HP losses from live USA walks."""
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
    if section == 9:
        # Measure the second warrior before contact. Record the actual
        # nearest observation so that a multi-tick step stays visible.
        actors = [r for r in records(lines, "actor") if r[0] in tick]
        path6 = [r for r in actors if r[1:3] == (6, 21)]
        if not path6:
            raise ValueError(f"No second warrior in {path}")
        for when in (975, 1032, 1050, 1085, 1118):
            row = min(path6, key=lambda r: abs(tick[r[0]]-when))
            for axis, pos in zip(("x", "z"), (row[4], row[6])):
                result.append((tick[row[0]], 6, axis, round(pos / 4096, 2)))
        # A repeated swipe can restart without any action-byte change.
        for prev, row in zip(path6, path6[1:]):
            if 1170 <= tick[row[0]] <= 1300 and row[15] == 352 and prev[15] != 352:
                result.append((tick[row[0]], 6, "pose", row[15]))

        # The placed runner in this room is independent of the hatch
        # on 8.4. Measure the first rise from its 78-unit floor.
        runner = [r for r in actors if r[1:3] == (8, 19) and 950 <= tick[r[0]] <= 1300]
        if runner:
            turn = min(runner, key=lambda r: abs(tick[r[0]]-999))
            result.append((tick[turn[0]], 8, "yaw", turn[20]))
            for prev, row in zip(runner, runner[1:]):
                if prev[5] <= 79*4096 < row[5]:
                    result.append((tick[row[0]], 8, "rise_y", round(row[5] / 4096, 2)))
                    break
            else:
                result.append((tick[runner[-1][0]], 8, "no_rise", 0))
    losses = [(b[5], "player", "loss", a[9]-b[9]) for a, b in zip(game, game[1:])
              if b[5] >= 1000 and a[9] > b[9]]
    if not result or not losses:
        raise ValueError(f"Missing actors or hits in {path}")
    return sorted(result + losses[:4], key=lambda row: row[0])


def face_contacts(path):
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    game = [r for r in records(lines, "game") if r[6:9] == (8, 4, 0x10d4d8)]
    tick = {r[0]: r[5] for r in game}
    states = [(tick[r[0]], r[3]) for r in records(lines, "face") if r[0] in tick and r[11] == 12]
    leaps = [(t, 12, "leap", state) for i, (t, state) in enumerate(states)
             if state == 6 and (not i or states[i-1][1] != 6)]
    hits = [(b[5], "player", "loss", a[9]-b[9]) for a, b in zip(game, game[1:])
            if b[5] >= 1000 and a[9] > b[9]]
    if not leaps or not hits or game[-1][5] < 2500:
        raise ValueError(f"Incomplete facehugger encounter in {path}")
    return sorted(leaps[:7] + hits[:8], key=lambda row: row[0])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("duck", type=Path, help="duck_encounters.py output for 78 79")
    parser.add_argument("motion", type=Path, help="check_motion.py output")
    parser.add_argument("--face", action="store_true", help="include the 8.4 survivor and HP trace")
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["engine", "section", "tick", "slot", "event", "value"])
    for section in (8, 9):
        for engine, path in (("DuckStation", args.duck / f"7{section}.log"),
                             ("Legacy", args.motion / f"L7S{section}-legacy" / "run.log")):
            for row in events(path, section):
                writer.writerow([engine, f"7.{section}", *row])
    if args.face:
        for engine, path in (("DuckStation", args.duck / "84.log"),
                             ("Legacy", args.motion / "L8S4-legacy" / "run.log")):
            for row in face_contacts(path):
                writer.writerow([engine, "8.4", *row])


if __name__ == "__main__":
    main()
