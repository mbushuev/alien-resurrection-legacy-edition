"""Audit an NTSC-U HD campaign run against paired original section captures.
Requires Pillow, a private build and --trace-hud-layout. Work only in fresh profiles.
"""
import argparse
import csv
import re
import subprocess
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import median

from PIL import Image
from check_campaign_hud import LEVELS, check, fixture, section_catalog
from check_hud_layout import ITEMS, RUN
from check_hud_vitals import check_overlay, read

MOVIES = ["intro", "inset", "explosion", "explosion-return", "title", "fade8", "return9",
          *[f"exit{n}" for n in LEVELS]]
WHEELS = ["--press", "2190:weapon_wheel:65", "--press", "2350:item_wheel:90"]
# Give all eight slots a three-digit reserve, three kits and seven cards.
# A one-tick availability flag exercises the prompt even in an empty room.
FULL = ["--poke", "2050:11bcbc:13ffffff:4", "--poke", "2120:a88c4:1:2",
        "--poke", "2124:a88c4:0:2", *WHEELS]
for address in range(0x11bcd4, 0x11bcf8, 4):
    FULL += ["--poke", f"2050:{address:x}:03e703e7:4"]
FULL_CASES = {"full-"+str(scale): ("2.1", aspect, scale, [2121, 2230, 2400], FULL)
              for scale, aspect in ((1, "4:3"), (2, "16:9"), (4, "21:9"))}
EXTRA = {
    **FULL_CASES,
    "narrow": ("2.1", "4:3", 1, [2130, 2230, 2320, 2400, 2450], ITEMS + WHEELS),
    "medium": ("2.1", "4:3", 2, [2130, 2230, 2320, 2400, 2450], ITEMS + WHEELS),
    "wide": ("6.1", "21:9", 3, [2130, 2230, 2320, 2400, 2450], ITEMS + WHEELS),
    "sprint": ("6.1", "16:9", 4, [1990, 2160, 2300, 2600], RUN),
    "oxygen": ("9.3", "16:9", 1, [1800, 2100, 2300],
               ["--poke", "2060:10d62a:5a0:2", "--poke", "2060:941fc:e10:4",
                "--poke", "2060:10c57c:10d62a:4", "--poke", "2220:10c57c:0:4"]),
}


def launch(args, case):
    folder = args.out / case
    folder.mkdir()
    if case in EXTRA:
        section, aspect, scale, shots, inputs = EXTRA[case]
        opts = fixture("section"+section)[0] + ["--aspect", aspect, "--scale", str(scale), *inputs]
        end = shots[-1] + 10
    else:
        opts, end, _, _ = fixture(case)
        shots = []
        if case.startswith("section"):
            # Match the original comparison run, down to the guest tick.
            shots = [int(next((args.paired/"orig"/case).glob("*.png")).stem)]
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", "modern",
           "--loc", "ru", "--renderer", "hw", "--gpu-driver", args.driver, "--scale", "2",
           "--trace-hud-layout", "--frames", str(end), *opts]
    if case in MOVIES:
        cmd.append("--trace-cd")
    for tick in shots:
        cmd.extend(["--shot", f"{tick}:{tick}.png"])
    with (folder/"run.log").open("xb") as log:
        subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, cwd=folder, timeout=600, check=True)
    print(case, "complete", flush=True)


# Internal map IDs, independently checked against the loading portrait.
ACTORS = {2: "call", 6: "distephano", 9: "christie"}
PALETTE = {"ripley": (90, 173, 48), "call": (96, 96, 96),
           "distephano": (41, 120, 120), "christie": (126, 132, 41)}


def color(word):
    return tuple(word >> n & 255 for n in (0, 8, 16))


def bright(im, box):
    pixels = [im.getpixel((x, y))[:3] for x in range(box[0], box[2]) for y in range(box[1], box[3])]
    peak = max(map(max, pixels))
    assert peak > 60, (box, peak)
    return tuple(int(median(c)) for c in zip(*(p for p in pixels if max(p) >= peak * .77)))


def check_hue(rgb, source):
    # Compare hue separately from the intentionally brighter lines and white
    # highlights. Silver has no hue, so check the spread of the channels.
    def spread(v):
        return max(v)-min(v)
    if not spread(source):
        assert spread(rgb) <= 5, (rgb, source)
        return
    assert spread(rgb) >= 30, (rgb, source)
    def hue(v):
        return [(c-min(v))/spread(v) for c in v]
    assert max(abs(c-s) for c, s in zip(hue(rgb), hue(source))) <= .12, (rgb, source)


def compare_pixels(args, case, hud, draws):
    folder = args.out / case
    orig = args.paired / "orig" / case
    prev = args.paired / "hd" / case
    image_path, = folder.glob("*.png")
    tick = int(image_path.stem)
    stock, _ = read(orig, args.driver, 3100)
    old, _ = read(prev, args.driver, 3100)
    assert tick in draws and stock[tick][2:4] == hud[tick][2:4], case
    assert stock[tick][12] == hud[tick][12] == old[tick][12], case
    assert all(old[i][-1] == row[-1] for i, row in hud.items()), (case, "visibility changed")
    source = color(stock[tick][12])
    with Image.open(orig/image_path.name) as a, Image.open(prev/image_path.name) as b, Image.open(image_path) as c:
        assert a.size == (640, 480) and b.size == c.size == (853, 480)
        native = bright(a, (30, 34, 41, 48))
        before = bright(b, (30, 31, 37, 40))
        after = bright(c, (30, 31, 37, 40))
        health = bright(c, (38, 49, 47, 54))
        stamina = bright(c, (61, 60, 74, 65))
        for value in (native, after, stamina):
            check_hue(value, source)
        if case == "section1.4":  # 25% health, red in both renderers
            assert health[0] > health[1]+50 and bright(a, (54, 35, 67, 45))[0] > 80
        else:
            check_hue(health, source)
    return [tick, *(" ".join(map(str, v)) for v in (source, native, before, after, health, stamina))]


def check_passes(folder, hud, end):
    pending, draws, seen, portraits = [], set(), set(), []
    closest, counts = {}, Counter()
    passes = 0
    tick = 0
    injected = False
    for line in (folder/"run.log").read_text(encoding="utf-8", errors="replace").splitlines():
        if line.startswith("[I hud "):
            tick = int(line.split("] ", 1)[1].split()[0])
            injected = False
        elif line.startswith("[I main ]") and ("poked 000A4610" in line or "poked 000A47A8" in line):
            # Scripted exits run after the eligibility snapshot, before display.
            assert tick == 3800
            injected = True
        elif "screen active:" in line:
            match = re.search(r"load_(\w+)\.png", line)
            if match and match[1] in PALETTE:
                portraits.append(match[1])
        elif line.startswith("[I stock]"):
            assert False, (folder, tick, "original HUD packets in Modern", line)
        elif line.startswith("[I panel]"):
            _, _, kind, *coords = line.split()
            x, y, w, h, *gaps = map(float, coords)
            counts[kind] += 1
            # Tracker scan bands intentionally meet the inside of the glass.
            gap = min(gaps)
            closest[kind] = min(closest.get(kind, gap), gap)
            assert gap >= (-.01 if kind == "tracker" else 1), (folder, tick, line)
            pending.append((kind, x, y, w, h))
        elif line.startswith("[I layout]"):
            width, height, enabled, rgb24, screen = map(int, line.split("] ", 1)[1].split())
            passes += 1
            seen.add(tick)
            assert bool(pending) == (bool(hud[tick][-1]) and not injected), (folder, tick, pending)
            if not pending:
                continue
            assert enabled and not rgb24 and not screen, (folder, tick, "covered by movie or loading screen")
            assert pending[0][0] == "vitals"
            if any(row[0] == "legend" for row in pending):
                assert sum(row[0] in ("slot", "empty") for row in pending) == 8
                if folder.name in FULL_CASES:
                    assert all(row[0] != "empty" for row in pending), (folder, tick, pending)
            draws.add(tick)
            actor = ACTORS.get(hud[tick][2], "ripley")
            assert color(hud[tick][12]) == PALETTE[actor], (folder, tick, actor, hud[tick][12])
            if portraits:
                assert portraits[-1] == actor, (folder, tick, portraits, actor)
            margin = round(height*28/720)
            for i, (name, x, y, w, h) in enumerate(pending):
                # The tracker enters from off screen during the pickup animation.
                assert (x >= 0 or name == "tracker") and y >= 0 and x+w <= width+.1 and y+h <= height+.1
                if name in ("weapon", "battery", "item", "vitals"):
                    edge = x if name == "vitals" else width-x-w
                    assert abs(edge-margin) <= .51, (folder, tick, name, edge, margin)
                    if name != "item":
                        edge = height-y-h if name == "weapon" else y
                        assert abs(edge-margin) <= .51, (folder, tick, name, edge, margin)
                for other, a, b, dw, dh in pending[:i]:
                    assert (a+dw <= x+.02 or x+w <= a+.02 or b+dh <= y+.02 or y+h <= b+.02), (
                        folder, tick, "overlap", name, other)
            pending.clear()
    # The frame-limit tick exits after the snapshot, before render_present.
    # Screenshots cause an extra pass on the same tick.
    assert not pending and seen == set(range(1, end)), (folder, len(seen), end)
    return draws, passes, portraits, closest, counts


def verify(args, case):
    folder = args.out / case
    if case in EXTRA:
        end = EXTRA[case][3][-1]+10
        status, movies = "pass", []
    else:
        _, end, movies, target = fixture(case)
        status = check(folder, case, end, movies, target, args.driver)[1]
        assert status in ("pass", "playback-only"), (case, status)
    hud, vital = read(folder, args.driver, end)
    draws, passes, portraits, closest, counts = check_passes(folder, hud, end)
    sample = [""]*7
    if case.startswith("section"):
        check_overlay(hud, vital)
        assert set(portraits) == {ACTORS.get(hud[min(draws)][2], "ripley")}, (case, portraits)
        sample = compare_pixels(args, case, hud, draws)
    if case in EXTRA and WHEELS[1] in EXTRA[case][4]:
        modes = {v[0]: v[17] for v in vital}
        assert modes[2230] == 1 and modes[2400] == 2, case
        assert all(counts[k] for k in ("item", "slot", "legend"))
    if case in FULL_CASES:
        assert counts["prompt"] and not counts["empty"], case
    if case == "sprint":
        assert counts["battery"]
    starts = [k for k in sorted(draws) if k-1 not in draws]
    ends = [k for k in sorted(draws) if k+1 not in draws]
    intervals = " ".join(f"{a}-{b}" for a, b in zip(starts, ends))
    assert all(b-a >= 5 for a, b in zip(starts, ends)), (case, intervals)
    return [case, status, end, passes, len(draws), intervals, " ".join(portraits),
            " ".join(map(str, movies)), *sample, *[closest.get(key, "") for key in PANELS]]


PANELS = ("vitals", "battery", "weapon", "item", "tracker", "slot", "empty", "legend", "prompt")


def report(args, cases):
    rows = [verify(args, case) for case in cases]
    with (args.out/"audit.csv").open("w", newline="", encoding="utf-8") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["case", "status", "ticks", "passes", "hud_ticks", "visible", "portraits", "movies",
                         "capture", "source", "original_cross", "old_cross", "new_cross", "hp", "stamina",
                         *[key+"_px" for key in PANELS]])
        writer.writerows(rows)
    print(len(rows), "cases", sum(r[3] for r in rows), "passes", sum(r[4] for r in rows), "visible ticks")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "out", "paired"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--driver", choices=["vulkan", "direct3d12"], default="vulkan")
    parser.add_argument("--group", choices=["sections", "movies", "extra", "full", "all"], default="all")
    parser.add_argument("--read", action="store_true", help="recheck existing output only")
    args = parser.parse_args()
    args.exe, args.cue = args.exe.resolve(strict=True), args.cue.resolve(strict=True)
    sections = [case for case, _, ok in section_catalog(args.cue) if ok]
    assert len(sections) == 75
    cases = {"sections": sections, "movies": MOVIES, "extra": list(EXTRA), "full": list(FULL_CASES),
             "all": [*EXTRA, *MOVIES, *sections]}[args.group]
    if not args.read:
        args.out.mkdir()
        with ThreadPoolExecutor(args.jobs) as pool:
            list(pool.map(lambda case: launch(args, case), cases))
    report(args, cases)


if __name__ == "__main__":
    main()
