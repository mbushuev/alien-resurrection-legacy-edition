"""Private NTSC-U transition tests. Requires Pillow and fresh output folders."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from itertools import groupby
from pathlib import Path
import re
import struct
import subprocess
import sys

from PIL import Image

LEVELS = [1, 2, 3, 5, 6, 7, 8, 9, 11, 12]
MOVIES = {0: 58157, 1: 59557, 2: 60685, 3: 94285, 20: 108101, 30: 109853, 40: 111357}


def section_catalog(cue):
    """Distinguish playable MAP sections from empty archive sentinels."""
    sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
    from extract_iso import Disc, parse_dir
    first = re.search(r'^\s*FILE\s+"([^"]+)"\s+BINARY', cue.read_text(encoding="utf-8-sig"), re.I | re.M)
    if not first:
        raise ValueError("Expected the USA MODE2/2352 CUE with a quoted first BIN")
    disc = Disc(cue.parent / first[1])
    try:
        pvd = disc.data(16)
        files = []
        parse_dir(disc, struct.unpack_from("<I", pvd, 158)[0],
                  struct.unpack_from("<I", pvd, 166)[0], "", files)
        pack = next(lba for path, lba, _ in files if path.split(";")[0].strip("/") == "PACK.BIN")
        data = disc.data(pack) + disc.data(pack+1)
        for i in range(struct.unpack_from("<I", data)[0]):
            name, size, offset = struct.unpack_from("<12sII", data, 4+i*20)
            match = re.match(rb"L(\d\d)S(\d\d)\.WAD", name)
            if not match:
                continue
            level, section = int(match[1]), int(match[2])
            if level not in LEVELS or not section:
                continue
            header = disc.data(pack + offset//2048)
            count = struct.unpack_from("<I", header, 16)[0]
            tags = [header[32+j*8:36+j*8][::-1].strip(b"\0 ") for j in range(count)]
            if b"MAP" not in tags and (size != 2048 or count):
                raise ValueError((name, size, tags))
            yield f"section{level}.{section}", size, bool(tags)
    finally:
        disc.f.close()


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
        # Health is lit in the actor palette, including neutral silver.
        # Look for the bright horizontal fill above its dark lower inset.
        return sum(max(rgba.getpixel((x, y))) > 135 and
                   max(rgba.getpixel((x, y + 6))) < 90
                   for y in range(48, 55) for x in range(33, 176))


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
    elif case == "fade8":
        level, section, end = 8, 4, 3500
        shots = [1824, 1825, 1826, 1950, 2592, 2593, 2594]
    elif case == "return9":
        level, section, end = 9, 9, 4200
        # The first prompt sends us to 9.1, which has a second save prompt.
        opts += ["--press", "3200:cross:6"]
        shots = [1680, 1880, 2180, 3100, 3240, 3900]
    elif case == "explosion":
        level, section = 2, 4
        # Point the section entry event at the disc's existing full-screen movie command.
        opts += ["--poke", "1556:1e2ee8:107c:2"]
        shots = [1800, 2300, 5500]
        movies = [30]
        end = 5600
    elif case == "explosion-return":
        # Separate, synthetic resumption test. Select 30.STR in the same full-screen
        # slot as 40.STR and use its real end-frame limit for this process only.
        level, section = 11, 1
        opts += ["--poke", "3650:96b94:1e:1", "--poke", "3650:96ba2:11e:2",
                 "--poke", "3800:a4610:0:2", "--poke", "3800:a4630:3:4",
                 "--poke", "3800:a45d6:1000:2", "--press", "5300:cross:6"]
        end, movies, destination = 6000, [30], 12
        shots = [3799, 4100, 4400, 5290, 5800]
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


def check(folder, case, end, movies, destination, driver="vulkan"):
    log = (folder/"run.log").read_text(encoding="utf-8", errors="replace")
    if driver:
        assert f"GPU device: {driver}, hardware renderer" in log, (case, "unexpected renderer")
    assert "SLUS-00633" in log, (case, "unsupported disc")

    def rows(tag):
        return [tuple(map(int, line.split("] ", 1)[1].split())) for line in log.splitlines()
                if line.startswith("[I "+tag)]
    hud, scene, view = rows("hud"), rows("scene"), rows("view")
    assert len(view) == end
    assert len(hud) == len(scene) == end and f"reached frame limit {end}" in log
    for i, (h, s) in enumerate(zip(hud, scene), 1):
        assert h[0] == s[0] == i
        v = view[i-1]
        assert v[0] == i and v[4:7] == (h[9], h[10], h[8]), (case, h, v)
        # Check the configured ratio as well as the wide bit. A fallback
        # that resets both to 4:3 must not skip this assertion. Pure guest
        # runs have no wide hardware viewport.
        if driver and h[2] in LEVELS and h[7] and v[4:7] == (368, 240, 0):
            assert v[1:4] == (1, 1, 1778), (case, "narrow engine frame", h, v)
        if h[-1]:
            assert (1 <= h[2] <= 12 and h[4] and not h[5] and not h[6] and h[7] and
                    not h[8] and h[12] and s[1] == 2 and s[3] != 1 and not s[6] & 0x8000
                    and s[9]), (case, "forbidden HUD", h, s)
    sectors = {int(l.split()[5]) for l in log.splitlines() if l.startswith("[I drive]") and
               len(l.split()) >= 7 and l.split()[5].isdigit()}
    for movie in movies:
        assert MOVIES[movie] in sectors, (case, movie, "no disc read")
        assert f"[I movie] {movie} sector " in log, (case, movie, "unrecognized presentation")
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
    elif case == "fade8":
        # Disc timing can shift entry by one field. Keep both
        # boundary assertions relative to the same entry, including PNGs.
        assert len(live) == 2, (case, live)
        start = live[0][0]
        assert start in (1543, 1544) and live == [(start, start+281), (start+1050, end)], live
        for tick in (1824, 1825, 1826, 1950, 2592, 2593, 2594):
            count = pixels(folder/f"{tick}.png")
            assert (count < 20 if start+281 < tick < start+1050 else count > 45), (case, tick, count)
    elif case == "return9":
        assert len(live) == 2 and live[0] in ((1596, 1701), (1597, 1702)), live
        assert live[1][0] > 3200 and live[1][1] == end and hud[-1][2:4] == (9, 1), live
    elif case == "intro":
        assert len(live) == 1 and live[0][0] >= 10800 and live[0][1] == end and rgb, live
    elif case == "explosion":
        assert len(rgb) == 1 and rgb[0][1]-rgb[0][0] > 600 and not live, (rgb, live)
        status = "playback-only"
    else:
        assert live and live[0][0] >= 1500 and live[0][1] == 3800, live
        if case == "inset":
            assert len(live) == 2 and live[-1] == (4557, end), live
            captures = list(folder.glob("*.png"))
            assert {int(path.stem) for path in captures} == {3799, 3801, 3820, 3970, 4170, 4550, 4551, 4552, 4556, 4557, 4561}
            for path in captures:
                count = pixels(path)
                assert (count < 20 if 3800 < int(path.stem) < 4557 else count > 45), (path, count)
        elif destination:
            assert len(live) == 2 and live[-1][1] == end and live[-1][0] >= 4800, live
            assert hud[-1][2:4] == (destination, 1), hud[-1]
            if movies:
                assert len(rgb) == 1 and rgb[0][1] - rgb[0][0] > (600 if case == "explosion-return" else 1200)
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
    parser.add_argument("--logic", action="store_true", help="run section survey without a GPU")
    parser.add_argument("--cases", nargs="+")
    args = parser.parse_args()
    args.out.mkdir()
    cmd = [args.exe.resolve(strict=True), "--disc", args.cue.resolve(strict=True), "--headless",
           "--save-dir", ".", "--profile", "modern", "--loc", "ru", "--renderer", "hw",
           "--gpu-driver", args.driver, "--scale", "2", "--aspect", "16:9", "--trace-controls", "--trace-cd"]
    if args.logic:
        if not args.sections:
            parser.error("--logic only supports --sections")
        cmd = cmd[:cmd.index("--renderer")] + ["--trace-controls"]
        args.driver = None
    cases = ["intro", "inset", "explosion", "explosion-return", "title", "fade8", "return9"] + [f"exit{n}" for n in LEVELS]
    if args.sections:
        cases = [case for case, _, playable in section_catalog(args.cue) if playable]
        assert len(cases) == 75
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
            result = check(folder, case, end, movies, destination, args.driver)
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
    assert all(row[1] in ("pass", "playback-only") for row in results)


if __name__ == "__main__":
    main()
