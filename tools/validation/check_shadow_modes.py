"""Private NTSC-U checks for the menu camera, shadows and the facehugger handoff."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess

from PIL import Image, ImageChops, ImageStat
from check_campaign_hud import fixture
from check_light_walk import capture


def records(folder, tag):
    prefix = f"[I {tag:5}] "
    with (folder / "run.log").open(encoding="utf-8", errors="replace") as log:
        for line in log:
            if line.startswith(prefix):
                yield line[len(prefix):].split()


def play(args, name, shots, options):
    dest = args.out / name
    dest.mkdir()
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", "modern",
           "--loc", "ru", "--renderer", "hw", "--gpu-driver", args.driver, "--scale", "2",
           "--aspect", "16:9", "--pgxp-cpu", "--pgxp-depth", "--trace-controls", "--trace-lighting",
           "--trace-hud-layout", "--trace-loc", "--frames", str(shots[-1]+4), *options]
    for frame in shots:
        cmd.extend(["--shot", f"{frame}:{frame}.png"])
    with (dest / "run.log").open("xb") as log:
        subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, cwd=dest, check=True, timeout=360)
    assert all((dest / f"{frame}.png").is_file() for frame in shots)
    return dest


def combat(args, key):
    # The HUD disappears at 1837 and 3922. Reproduce both a held button
    # crossing those edges and a fresh click within the non-live period.
    options = fixture("section8.4")[0] + ["--path-tracing"]
    for first in (1810, 3900):
        options += ["--press", f"{first}:{key}:40", "--press", f"{first+45}:{key}:5"]
    dest = play(args, key, [1836, 1844, 1862, 2358, 3919, 3929, 3956, 4030], options)
    buttons = {int(r[0]): int(r[1], 16) for r in records(dest, "input")}
    assert not any(buttons[t] & 8 for t in range(1790, 4010)), key
    assert not any(buttons[t] & 0x4000 for t in [1837, 1844, 3922, 3929]), key
    infected = next(int(r[0]) for r in records(dest, "vital") if int(r[0]) > 1600 and int(r[3]))
    dead = next(int(r[0]) for r in records(dest, "scene") if int(r[0]) > infected and int(r[7]) <= 0)
    assert 2200 < infected < 2500 and 3700 < dead < 4010, (key, infected, dead)
    print(key, "infection", infected, "death", dead, "no Start")


def menu(args):
    opts = ["--skip-intro", "--hd-textures"]
    ticks = [900, 1100, 1290, 1470, 1800, 2090, 2790, 3450, 3600, 3780, 4000, 4200, 4600, 4850, 5100]
    dest = play(args, "title", ticks, opts + ["--path-tracing"])
    control = play(args, "standard", ticks[:6], opts + ["--no-path-tracing"])
    maps = {int(r[1]) for r in records(dest, "shadow") if r[2:4] == ["1", "1"]}
    assert 30 in maps and any(1 <= i <= 12 for i in maps), maps
    assert not list(records(control, "settle"))
    assert len(list(records(dest, "settle"))) >= 6
    # The HD art has a transparent lip over the moving world. Only the
    # opaque 54/53 guest lines can be identical between lighting modes.
    for tick in ticks[:6]:
        with Image.open(dest/f"{tick}.png") as on, Image.open(control/f"{tick}.png") as off:
            diff = ImageChops.difference(on.convert("RGB"), off.convert("RGB"))
            assert on.height == 480
            assert diff.crop((0, 120, on.width, 360)).getbbox(), tick
            assert not diff.crop((0, 0, on.width, 108)).getbbox(), ("header", tick)
            assert not diff.crop((0, 374, on.width, 480)).getbbox(), ("footer", tick)
    print("traced maps", sorted(maps), "opaque strips intact")


def tunnel(args):
    # A phase comparison alone misses changes common to every ray seed.
    # Measure the central strip on the same display ticks on each run.
    centers = (1207, 1535, 1612)
    shots = [tick + d for tick in centers for d in (-1, 0, 1)]
    dest = play(args, "tunnel", shots, ["--skip-intro", "--hd-textures",
                                       "--path-tracing", "--path-shadows"])
    modes = {tuple(map(int, row[2:4])) for row in records(dest, "shadow") if row[1] == "30"}
    assert modes == {(1, 1)}, modes
    means = {}
    for tick in shots:
        with Image.open(dest / f"{tick}.png") as im:
            strip = im.crop((0, im.height * 10 // 36, im.width, im.height * 27 // 36))
            means[tick] = ImageStat.Stat(strip.convert("L")).mean[0]
    for tick in centers:
        a, b, c = (means[tick + d] for d in (-1, 0, 1))
        print("tunnel", tick, round(a, 2), round(b, 2), round(c, 2))
        # A pulsing tube at the first corner. Both later shots face a
        # static wall, where only slight perspective changes are expected.
        assert min(a, b, c) > 8 and abs(b - (a + c) / 2) < (2.5 if tick == 1207 else 1.5), tick


def matrix(args):
    for name, pt, direct, options in [
            ("path", 1, 1, ["--path-tracing"]),
            ("maps", 1, 0, ["--path-tracing", "--no-path-shadows"]),
            ("local", 0, 0, ["--no-path-tracing", "--ray-tracing", "--path-shadows"]),
            ("plain", 0, 0, ["--no-path-tracing", "--no-ray-tracing"]),
            ("soft", 0, 0, ["--path-tracing", "--no-contrast-lighting"])]:
        capture(args, (name, 2, 43, [27, 39], ["--force-flashlight", *options]))
        dest = args.out / name
        modes = {tuple(map(int, row[2:5])) for row in records(dest, "shadow") if row[1] == "3"}
        assert modes == {(pt, direct, 1)}, (name, modes)
        assert bool(list(records(dest, "settle"))) == bool(pt), name
    with Image.open(args.out/"path/27.png") as a, Image.open(args.out/"maps/27.png") as b:
        assert ImageChops.difference(a.convert("RGB"), b.convert("RGB")).getbbox()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", default="vulkan")
    parser.add_argument("--cases", nargs="+", default=["menu", "tunnel", "matrix", "menu_enter", "menu_click"],
                        choices=["menu", "tunnel", "matrix", "menu_enter", "menu_click"])
    parser.add_argument("--jobs", type=int, default=1)
    args = parser.parse_args()
    args.scale = 3
    for key in ("exe", "cue", "states"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    args.out.mkdir()

    def run(case):
        if case == "menu":
            menu(args)
        elif case == "tunnel":
            tunnel(args)
        elif case == "matrix":
            matrix(args)
        else:
            combat(args, case)

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        list(pool.map(run, args.cases))


if __name__ == "__main__":
    main()
