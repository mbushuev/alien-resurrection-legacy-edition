"""Private NTSC-U regression. Use copies of saves, new OUT and packaged EXE."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import csv
from pathlib import Path
import struct

import numpy as np
from PIL import Image

from check_light_walk import capture, TORCH


def pulse_cases():
    pulse = []
    for k in (42, 62, 82, 102, 122, 142):
        pulse += ["--press", f"+{k}:flashlight:4"]
    pan = ["--mouse", "+79:29:5:1", "--mouse", "+109:29:-5:-1"]
    shots = [*range(30, 60), *range(68, 73), *range(88, 97), 111, 122, 129, 148, 159]
    yield "pt", 1, 165, shots, ["--path-tracing", *pulse, *pan, "--trace-controls"]
    for i in [1, 2]:
        yield f"idle{i}", i, 208, range(181, 203), ["--path-tracing", *TORCH, "--trace-actors"]
    yield "local2", 2, 208, range(181, 203), ["--no-path-tracing", "--ray-tracing", *TORCH]


def crop(p):
    with Image.open(p) as im:
        assert im.size == (2133, 1200)
        return np.asarray(im.convert("L"), np.float32)[200:1000, 256:1856]


def stripe(path, ticks):
    # A vertical pattern gives a coherent column mean. Differencing
    # removes fixed panel edges, but a pan can move real edges too.
    signal = np.stack([crop(path/f"{k}.png").mean(0) for k in ticks])
    freq = abs(np.fft.rfft(np.diff(signal, axis=0), axis=-1)) / 800.0
    return float(freq[:, 90:112].max())


def idle(path):
    a = np.stack([crop(path/f"{k}.png") for k in range(181, 203)])
    return float(abs(np.diff(a, axis=0)).mean())


def temporal(path):
    return [stripe(path/"pt", range(30, 60)), stripe(path/"pt", range(88, 97)),
            idle(path/"idle1"), idle(path/"idle2"), idle(path/"local2")]


def live_cases(route):
    # Both use a copy of the 2170 lead from check_frame_time.py
    # --save-lead as slot-01.state. No pokes after loading.
    run = ["--stick", "+130:920:128:0:128:128"]
    if route == "7.8":
        turn = ["--stick", "+130:350:128:0:128:128", "--mouse", "+478:45:22:0"]
        shots = [480, 594, 628, 646, 672, 706, 760, 810, 860, 896, 925, 948, 966]
        end = 974
    else:
        turn = ["--stick", "+130:300:128:0:128:128", "--mouse", "+410:62:25:0"]
        shots = [421, 467, 494, 520, 548, 574, 602, 640, 682, 720, 754, 805, 846, 913]
        end = 920
    for name, move in (("run", run), ("turn", turn)):
        omit = "--omit-rear-actors" if route == "7.8" else "--omit-rear-warriors"
        for mode, flags in (("on", []), ("off", [omit])):
            opts = ["--path-tracing", "--trace-actors", *TORCH, *move, *flags, "--trace-controls"]
            yield name+mode, 1, end, shots, opts


def lines(path):
    return (path/"run.log").read_text(encoding="utf-8", errors="replace").splitlines()


def records(log, tag):
    return [s[10:].split() for s in log if s.startswith(f"[I {tag:5}]")]


def frame(p):
    with Image.open(p) as im:
        return np.asarray(im.convert("RGB"), np.int16)


def combat(path, route):
    rows = []
    for name in ("run", "turn"):
        on, off = path/(name+"on"), path/(name+"off")
        log, control = lines(on), lines(off)
        for tag in ("actor", "game", "vital", "basis"):
            assert records(log, tag) and records(log, tag) == records(control, tag), (name, tag)
        axes = {int(r[0]): np.array(r[10:14], float) for r in records(log, "basis")}
        actors = records(log, "actor")
        hp = {int(r[0]): int(r[9]) for r in records(log, "game")}
        for f in sorted(on.glob("*.png")):
            tick = 2170 + int(f.stem)
            # Camera-space forward, divided by eight for these fixtures.
            # Not a visibility test. The on/off image pair measures hits.
            depth = []
            if tick in axes:
                for r in actors:
                    if int(r[0]) != tick:
                        continue
                    q = np.array([int(v)/4096 for v in r[4:7]] + [1])
                    depth.append(f"{r[1]}/{r[2]}/{round(axes[tick]@q/8)}/{r[15]}")
            delta = abs(frame(f) - frame(off/f.name)).max(-1)
            rows.append([route, name, tick, hp.get(tick), " ".join(depth),
                         np.count_nonzero(delta), np.count_nonzero(delta >= 3), delta.max()])
    return rows


def rear_hit(row):
    # A crossing actor can have a limb behind the camera even while its
    # centre is in front. Require at least one pair with the centre behind.
    kind = "15" if row[0] == "7.8" else "21"
    targets = [entry.split("/") for entry in row[4].split()]
    return row[3] and row[5] and any(t[1] == kind and int(t[2]) < 0 for t in targets)


def layer_cases():
    for index in (1, 2, 3, 6, 8):
        for name, flag in (("all", []), ("glass", ["--no-path-glass"]), ("fx", ["--no-path-particles"])):
            yield f"{name}{index}", index, 48, [9, 27, 42], ["--path-tracing", *flag]


def layers(path):
    rows = []
    for index in (1, 2, 3, 6, 8):
        root = path/f"all{index}"
        status = records(lines(root), "layers")
        assert status and max(int(row[2]) for row in status) > 0
        for tick in (9, 27, 42):
            full = frame(root/f"{tick}.png")
            for mode in ("glass", "fx"):
                delta = abs(full - frame(path/f"{mode}{index}"/f"{tick}.png")).max(-1)
                rows.append([index, tick, mode, np.count_nonzero(delta), np.count_nonzero(delta >= 3), delta.max()])
    return rows


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument("--"+key, type=Path, required=True)
    parser.add_argument("--driver", default="vulkan")
    parser.add_argument("--route", choices=("pulse", "layers", "7.8", "7.9"), default="pulse")
    args = parser.parse_args()
    for key in ("exe", "cue", "states"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.scale = 5 if args.route == "pulse" else 3
    live = args.route in ("7.8", "7.9")
    data = (args.states/"slot-01.state").read_bytes()
    marker = data.rfind(b"HOST")
    expected = 2170 if live else 196370
    if marker < 0 or struct.unpack_from("<q", data, marker+4)[0] != expected:
        raise ValueError(f"Need local fixture at {expected}")
    args.out.mkdir()
    specs = live_cases(args.route) if live else layer_cases() if args.route == "layers" else pulse_cases()
    with ThreadPoolExecutor(max_workers=2) as pool:
        list(pool.map(lambda spec: capture(args, spec), specs))
    for directory in args.out.iterdir():
        log = lines(directory)
        assert any("GPU device: "+args.driver in row for row in log)
        if directory.name != "local2":
            assert any("[I path ] section " in row and " rooms " in row for row in log)
    with (args.out/(args.route+".csv")).open("x", newline="") as output:
        writer = csv.writer(output)
        if live:
            writer.writerow("route input tick hp id/type/depth/pose pixels above_2 peak".split())
            rows = combat(args.out, args.route)
            writer.writerows(rows)
            assert len(rows) == (26 if args.route == "7.8" else 28)
            assert any(rear_hit(r) for r in rows)
        elif args.route == "layers":
            writer.writerow("slot tick mode pixels above_2 peak".split())
            rows = layers(args.out)
            writer.writerows(rows)
            for mode in ("glass", "fx"):
                assert max(row[-1] for row in rows if row[2] == mode) >= 3
        else:
            writer.writerow("pulse pan idle1 idle2 local2".split())
            values = temporal(args.out)
            writer.writerow(values)
            print(values)
            # Slot 1 has real scene illumination pulses at rest. Only
            # threshold static differences in the quiet slot 2 scene.
            assert values[0] < 0.18 and max(values[3:]) < 0.20


if __name__ == "__main__":
    main()
