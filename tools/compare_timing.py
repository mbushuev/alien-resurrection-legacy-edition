"""Compare SLUS-00633 attract runs using identical CD commands as landmarks.

Run Reborn without input with --headless --frames 16620 --trace-cd --show-fps.
Pass its combined log here. Use --duck to supply a fresh timestamped DuckStation
Dev log. Otherwise compare to the archived reference. See the research log.
"""
import argparse
import csv
from pathlib import Path
import re
from statistics import median, mean

REFERENCE = Path(__file__).resolve().parents[1] / "docs/research/2026-12-26-timing.csv"
HZ = 33868800 / 566107
# MSF addresses include the 150-sector lead-in. LBAs below exclude it.
EVENTS = [
    ("ReadS", 60685, "film"),
    ("ReadN", 58044, "after_film"),
    ("ReadN", 364, "menu_assets"),
    ("Play", None, "menu"),
    ("ReadN", 364, "demo_load"),
    ("ReadN", 28962, "demo_assets_end"),
    ("ReadN", 364, "menu_reload"),
    ("Play", None, "menu_again"),
    ("ReadN", 364, "demo2_load"),
]
WINDOWS = [("film", "after_film"), ("menu", "demo_load"),
           ("demo_assets_end", "menu_reload"), ("menu_again", "demo2_load")]


def extract(path, duck):
    marks, samples = {}, []
    for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
        if duck:
            time = re.match(r"\[\s*([\d.]+)\]", line)
            if not time:
                continue
            t = float(time[1])
            perf = re.search(r"PerfMon: FPS: ([\d.]+) VPS: ([\d.]+)", line)
            if perf:
                samples.append((t, float(perf[1]), float(perf[2])))
            cmd = re.search(r"CDROM: (ReadN|ReadS|Play)\s+(\d+:\d+:\d+|Track=0)", line)
            if not cmd:
                continue
            op, addr = cmd.groups()
            lba = None
            if op != "Play":
                m, s, f = map(int, addr.split(":"))
                lba = (m * 60 + s) * 75 + f - 150
        else:
            perf = re.search(r"frame (\d+): game ([\d.]+) fps", line)
            if perf:
                samples.append((int(perf[1]) / HZ, float(perf[2]), HZ))
            cmd = re.search(r"\[I drive\] (\d+) (06|1B|03) \d+ (\d+) ", line)
            if not cmd:
                continue
            t = int(cmd[1]) / HZ
            op = {"06": "ReadN", "1B": "ReadS", "03": "Play"}[cmd[2]]
            lba = None if op == "Play" else int(cmd[3])
        if len(marks) < len(EVENTS):
            expected, sector, label = EVENTS[len(marks)]
            if (op, lba) == (expected, sector):
                marks[label] = t
    if len(marks) != len(EVENTS):
        raise ValueError(f"{path.name} missing {EVENTS[len(marks)][2]} or earlier CD log data")
    return marks, samples


def archived(path, name):
    marks, samples = {}, []
    with path.open(encoding="utf-8", newline="") as f:
        for row in csv.DictReader(f):
            if row["run"] != name:
                continue
            t = float(row["seconds"])
            if row["event"]:
                marks[row["event"]] = t
            else:
                samples.append((t, float(row["fps"]), float(row["vps"])))
    if list(marks) != [e[2] for e in EVENTS]:
        raise ValueError(f"Incomplete {name} series in {path}")
    return marks, samples


def export(path, runs):
    with path.open("x", encoding="utf-8", newline="") as f:
        writer = csv.writer(f, lineterminator="\n")
        writer.writerow(["run", "seconds", "event", "fps", "vps"])
        for name, (marks, samples) in runs.items():
            for label, t in marks.items():
                writer.writerow([name, f"{t:.5f}", label, "", ""])
            for t, fps, vps in samples:
                if marks["film"] <= t <= marks["demo2_load"]:
                    writer.writerow([name, f"{t:.5f}", "", f"{fps:.2f}", f"{vps:.3f}"])


def metrics(marks, samples):
    out = {}
    for start, end in [("after_film", "menu"), ("after_film", "demo_load"),
                       ("after_film", "menu_again"), ("after_film", "demo2_load"),
                       ("demo_load", "demo_assets_end"), *WINDOWS]:
        out[f"{start} to {end} (s)"] = marks[end] - marks[start]
    for start, end in WINDOWS:
        # Keep whole one-second windows inside the scene and trim transitions.
        inside = [(fps, vps) for t, fps, vps in samples
                  if marks[start] + 2 <= t < marks[end] - 1]
        if len(inside) < 20:
            raise ValueError(f"Too few performance samples in {start}")
        fps, vps = zip(*inside)
        if abs(median(vps) - HZ) > 0.5:
            raise ValueError("Reference did not run at NTSC speed")
        out[f"{start} mean FPS"] = mean(fps)
        out[f"{start} median FPS"] = median(fps)
    return out


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("arle", metavar="reborn", nargs="?", type=Path)
    parser.add_argument("--duck", type=Path)
    parser.add_argument("--before", type=Path, help="instrumented pre-fix log")
    parser.add_argument("--check", action="store_true", help="fail on a large timing regression")
    parser.add_argument("--csv", type=Path, help="create a new normalized evidence file")
    args = parser.parse_args()
    runs = {name: extract(path, name == "DuckStation") if path else archived(REFERENCE, name)
            for name, path in [("DuckStation", args.duck), ("Before", args.before),
                               ("ARLE", args.arle)]}
    ref, old, new = [metrics(*data) for data in runs.values()]
    print(f"{'Interval or metric':36} {'Duck':>9} {'Before':>9} {'Reborn':>9} {'Delta':>9}")
    for key in ref:
        print(f"{key:36} {ref[key]:9.3f} {old[key]:9.3f} {new[key]:9.3f} {new[key]-ref[key]:+9.3f}")
    if args.csv:
        export(args.csv, runs)
    if args.check:
        # Broad smoke-test margins allow sampling jitter. They do not certify parity.
        failures = [key for key in ref if abs(new[key] - ref[key]) >
                    (1.0 if key.endswith("(s)") else 3.0)]
        if failures:
            raise SystemExit("Outside timing margins for " + ", ".join(failures))


if __name__ == "__main__":
    main()
