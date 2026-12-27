"""Private NTSC-U transition tests. Requires Pillow and fresh output folders."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from itertools import groupby
from pathlib import Path
import subprocess

from PIL import Image

LEVELS = [1, 2, 3, 5, 6, 7, 8, 9, 11, 12]
SECTIONS = [6, 6, 6, 11, 11, 10, 7, 12, 10, 7]
MOVIES = {0: 58157, 1: 59557, 2: 60685, 3: 94285, 20: 108101, 30: 109853, 40: 111357}


def intervals(rows, flag):
    groups = []
    for yes, group in groupby(rows, flag):
        if yes:
            ticks = list(group)
            groups.append((ticks[0][0], ticks[-1][0]))
    return groups


def pixels(path):
    with Image.open(path) as im:
        assert im.size == (853, 480), im.size
        rgba = im.convert("RGB")
        return sum(g > r+15 and g > b+12 for y in range(10, 60) for x in range(14, 175)
                   for r, g, b in [rgba.getpixel((x, y))])


def fixture(case):
    opts = ["--skip-intro", "--press", "865:cross:8", "--press", "1920:cross:6"]
    shots = []
    movies = []
    end = 6400
    destination = None
    if case == "intro":
        return ["--press", "9180:cross:8", "--press", "10300:cross:6"], 11550, [0, 1, 2], 1
    if case.startswith("section"):
        level, section = map(int, case[7:].split("."))
        end = 3100
    elif case == "explosion":
        level, section = 2, 4
        # Point the section entry event at the disc's existing full-screen movie command.
        opts += ["--poke", "1556:1e2ee8:107c:2"]
        shots = [1800, 2300, 5500]
        movies = [30]
        end = 5600
    elif case == "inset":
        level, section = 2, 1
        opts += ["--poke", "3800:a87b4:4:2", "--poke", "3800:a47a8:1:1"]
        shots = [3799, 3801, 3820, 3970, 4170, 4550, 4551, 4552, 4556, 4557, 4561]
        movies = [20]
        end = 4800
    else:
        level = 2 if case == "title" else int(case[4:])
        section = 4 if level == 1 else 1
        reason = 2 if case == "title" else 1 if level == 12 else 3
        opts += ["--poke", "3800:a4610:0:2", "--poke", f"3800:a4630:{reason}:4",
                 "--poke", "3800:a45d6:1000:2"]
        shots = [3799, 3820, 4100]
        if reason == 3:
            destination = LEVELS[LEVELS.index(level)+1]
            tick = 6100 if level == 11 else 4800
            opts += ["--press", f"{tick}:cross:6"]
            shots += [tick-30, tick+40]
            if level == 11:
                movies = [40]
                end = 7200
        elif reason == 1:
            movies = [3]
            end = 17450
            shots += [9400, 11000, 16300]
        else:
            end = 5100
        shots += [end-20]
    dest = f"{level+256*section:x}:2"
    if (level, section) != (1, 4):
        for addr in ("a4612", "96bbe"):
            opts += ["--poke", f"874:{addr}:{dest}"]
    for shot in shots:
        opts += ["--shot", f"{shot}:{shot}.png"]
    return opts, end, movies, destination


def check(folder, case, end, movies, destination):
    log = (folder/"run.log").read_text(encoding="utf-8", errors="replace")
    def rows(tag):
        return [tuple(map(int, line.split("] ", 1)[1].split())) for line in log.splitlines()
                if line.startswith("[I "+tag)]
    hud, scene = rows("hud"), rows("scene")
    assert len(hud) == len(scene) == end and f"reached frame limit {end}" in log
    for i, (h, s) in enumerate(zip(hud, scene), 1):
        assert h[0] == s[0] == i
        if h[-1]:
            assert (1 <= h[2] <= 12 and h[4] and not h[5] and not h[6] and h[7] and
                    not h[8] and h[12] and s[1] == 2 and s[3] != 1 and not s[6] & 0x8000
                    and s[9]), (case, "forbidden HUD", h, s)
    sectors = {int(l.split()[5]) for l in log.splitlines() if l.startswith("[I drive]") and
               len(l.split()) >= 7 and l.split()[5].isdigit()}
    for movie in movies:
        assert MOVIES[movie] in sectors, (case, movie, "no disc read")
    live = intervals(hud, lambda h: h[-1])
    rgb = intervals(hud, lambda h: h[8])
    status = "pass"
    if case.startswith("section"):
        level, section = map(int, case[7:].split("."))
        assert any(h[2:4] == (level, section) and h[4] and h[2] != 30 and h[4] != 1103452 for h in hud)
        if not live:
            status = "no-play-window"
        elif any(b-a < 5 for a, b in live):
            status = "review"
    elif case == "intro":
        assert len(live) == 1 and live[0][0] >= 10800 and live[0][1] == end and rgb, live
    elif case == "explosion":
        assert len(rgb) == 1 and rgb[0][1]-rgb[0][0] > 600 and not live, (rgb, live)
        status = "playback-only"
    else:
        assert live and live[0][0] >= 1500 and live[0][1] == 3800, live
        if case == "inset":
            assert len(live) == 2 and live[-1] == (4557, end), live
            for path in folder.glob("*.png"):
                count = pixels(path)
                assert (count < 20 if 3800 < int(path.stem) < 4557 else count > 45), (path, count)
        elif destination:
            assert len(live) == 2 and live[-1][1] == end and live[-1][0] >= 4800, live
            assert hud[-1][2:4] == (destination, 1), hud[-1]
            if movies:
                assert len(rgb) == 1 and rgb[0][1] - rgb[0][0] > 1200
        else:
            assert len(live) == 1 and hud[-1][2] >= 30, (live, hud[-1])
            if movies:
                assert len(rgb) == 1 and rgb[0][1] - rgb[0][0] > 5500
    def times(pairs):
        return " ".join(f"{a}-{b}" for a, b in pairs)
    return [case, status, end, " ".join(map(str, movies)), times(rgb), times(live),
            f"{hud[-1][2]}.{hud[-1][3]}"]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--driver", choices=("vulkan", "direct3d12"), default="vulkan")
    parser.add_argument("--sections", action="store_true", help="survey section starts instead of exits")
    parser.add_argument("--cases", nargs="+")
    args = parser.parse_args()
    args.out.mkdir()
    cmd = [args.exe.resolve(strict=True), "--disc", args.cue.resolve(strict=True), "--headless",
           "--save-dir", ".", "--profile", "modern", "--loc", "ru", "--renderer", "hw",
           "--gpu-driver", args.driver, "--scale", "2", "--trace-controls", "--trace-cd"]
    cases = ["intro", "inset", "explosion", "title"] + [f"exit{n}" for n in LEVELS]
    if args.sections:
        cases = [f"section{n}.{s}" for n, count in zip(LEVELS, SECTIONS) for s in range(1, count+1)]
    if args.cases:
        assert set(args.cases) <= set(cases)
        cases = args.cases

    def launch(case):
        opts, end, movies, destination = fixture(case)
        folder = args.out / case
        folder.mkdir()
        try:
            with (folder/"run.log").open("xb") as log:
                subprocess.run(cmd + opts + ["--frames", str(end)], stdout=log, stderr=subprocess.STDOUT,
                               cwd=folder, timeout=300, check=True)
            result = check(folder, case, end, movies, destination)
        except (AssertionError, subprocess.SubprocessError) as exc:
            print(case, repr(exc)[:280], flush=True)
            result = [case, "failed", end, "", "", "", ""]
        return result

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        results = list(pool.map(launch, cases))
    with (args.out/"summary.csv").open("x", encoding="utf-8", newline="") as out:
        writer = csv.writer(out, lineterminator="\n")
        writer.writerow(["case", "status", "ticks", "movies", "rgb24", "hud", "last_section"])
        writer.writerows(results)
    print(len(results), "cases", [row[:2] for row in results if row[1] != "pass"])
    assert not any(row[1] == "failed" for row in results)


if __name__ == "__main__":
    main()
