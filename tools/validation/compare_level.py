"""Print comparable USA menu and level-one CD intervals in seconds from complete runs."""
import argparse
import csv
from pathlib import Path
import sys

HZ = 33868800 / 566107


def events(path):
    with path.open(encoding="utf-8", errors="replace") as log:
        for line in log:
            if "D/CDROM: " in line:
                op, *details = line.split("D/CDROM: ")[1].split()
                if op in ("Play", "ReadN", "ReadS"):
                    stamp = float(line.split("]")[0][1:])
                    if op == "Play":
                        yield stamp, "play"
                    else:
                        m, s, f = map(int, details[-1].split(":"))
                        yield stamp, (m*60+s)*75+f-150
            elif line.startswith("[I drive]"):
                frame, cmd, _, target, _ = line.split("] ")[1].split()
                if cmd in ("03", "06", "1B"):
                    yield int(frame)/HZ, "play" if cmd == "03" else int(target)


def intervals(path):
    seq = list(events(path))
    marks = {}
    for stamp, sector in seq:
        marks.setdefault(sector, stamp)
    play = marks["play"]
    level = [(t, s) for t, s in seq if t >= play]
    reads = {}
    for stamp, sector in level:
        reads.setdefault(sector, stamp - play)
    return [marks[58044] - marks[60685], play - marks[58044], play - marks[60685],
            marks[33565] - marks[33560], reads[364], reads[16283] - reads[16145],
            reads[45260] - reads[364], reads[45260], reads[45325], reads[40914],
            reads[40928], reads.get(40930), len(level)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("logs", nargs="+", type=Path, help="DuckStation Dev or Reborn --trace-cd logs")
    args = parser.parse_args()
    writer = csv.writer(sys.stdout, lineterminator="\n")
    writer.writerow(["run", "film", "after_film_to_play", "film_to_play", "33560_to_33565",
                     "play_to_364", "16145_to_16283", "364_to_45260", "play_to_45260",
                     "play_to_45325", "play_to_40914", "play_to_40928", "play_to_40930", "commands_from_play"])
    for path in args.logs:
        *times, count = intervals(path)
        writer.writerow([path.parent.name, *[f"{t:.5f}" if t is not None else "" for t in times], count])


if __name__ == "__main__":
    main()
