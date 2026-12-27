"""Private USA HUD brightness and warning tests. Run normally with Python and Pillow."""
import argparse
import csv
import subprocess
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import median

from PIL import Image
from check_campaign_hud import fixture
from check_hud_vitals import read

# The same player block is used in each room. Leave enough time between
# samples to separate the damage response from the persistent warning.
HP = {2050: 4096, 2130: 2089, 2210: 2048, 2290: 1065,
      2370: 1024, 2450: 1, 2530: 4096}
DAMAGE = [arg for tick, hp in list(HP.items())[1:]
          for arg in ("--poke", f"{tick-40}:10d620:{hp:x}:2")]
RUN = ["--stick", "2010:365:128:0:128:128", "--press", "2010:sprint:365"]
# Register a concurrent infection timer underwater. Hit both sides of 25%.
TIMERS = ["--poke", "2060:10d62a:5a0:2", "--poke", "2060:941fc:e10:4",
          "--poke", "2060:10c57c:10d62a:4",
          "--poke", "2140:10d62a:390:2", "--poke", "2140:10d62c:2b0:2",
          "--poke", "2170:10d62a:384:2", "--poke", "2170:10d62c:2a3:2"]
CASES = {
    "ripley": ("8.1", [2050], []),
    "call": ("2.1", [2050], []),
    "christie": ("9.1", [2050], []),
    "damage": ("6.1", list(HP), DAMAGE),
    "sliver": ("6.1", [2450, 2530], DAMAGE),
    "sprint": ("6.1", [1990, 2180, 2270, 2320, 2360, 2410, 2440, 2480, 2670], RUN),
    "timers": ("9.3", [2100, 2143, 2173], TIMERS),
}


def capture(args, name):
    section, shots, inputs = CASES[name]
    folder = args.out / name
    folder.mkdir()
    small = name == "sliver"
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", "modern",
           "--loc", "ru", "--renderer", "hw", "--gpu-driver", args.driver, "--scale", "1" if small else "3",
           "--aspect", "4:3" if small else "16:9", "--trace-hud-layout", "--frames", str(shots[-1]+10),
           *fixture("section"+section)[0], *inputs]
    for tick in shots:
        cmd.extend(["--shot", f"{tick}:{tick}.png"])
    with (folder/"run.log").open("xb") as log:
        subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, cwd=folder, timeout=300, check=True)


def rgb(im, box, fraction=.8):
    # Ignore ticks on the glass. For small text use only the brightest ink.
    x0, y0, x1, y1 = box
    pixels = [im.getpixel((x, y))[:3] for y in range(y0, y1) for x in range(x0, x1)]
    pixels.sort(key=max, reverse=True)
    return tuple(round(median(c)) for c in zip(*pixels[:max(1, round(len(pixels)*fraction))]))


def luma(im, box):
    x0, y0, x1, y1 = box
    total = 0
    for y in range(y0, y1):
        for x in range(x0, x1):
            r, g, b = im.getpixel((x, y))[:3]
            total += .2126*r + .7152*g + .0722*b
    return round(total / ((x1-x0)*(y1-y0)), 2)


def matches(sample, expected):
    r, g, b = sample
    return {"amber": r > g+15 and g > b+25,
            "red": r > g+60 and r > b+60,
            "blue": b > g+10 and g > r+30,
            "cyan": g > r+12 and abs(g-b) < 8,
            "empty": max(sample) < 35}[expected]


def verify(args, name):
    folder = args.out / name
    section, shots, _ = CASES[name]
    hud, vital = read(folder, args.driver, shots[-1]+10)
    traces = {v[0]: v for v in vital}
    log = (folder/"run.log").read_text(encoding="utf-8", errors="replace").splitlines()
    hp = {int(l.split()[2]): int(l.split()[9]) for l in log if l.startswith("[I scene]")}
    assert any(l.startswith("[I panel] vitals") for l in log)
    if name == "sprint":
        assert any("stamina exhausted" in l for l in log)
    for tick in shots:
        assert hud[tick][-1] and hud[tick][2:4] == tuple(map(int, section.split(".")))
        with Image.open(folder/f"{tick}.png") as im:
            if name == "sliver":
                assert im.size == (320, 240) and hp[tick] == HP[tick]
                sample = rgb(im, (17, 24, 19, 27), .5)
                if not args.baseline:
                    assert matches(sample, "red" if tick == 2450 else "cyan"), (name, tick, sample)
                yield [name, tick, hp[tick], *([""]*6), "sliver=" + "/".join(map(str, sample))]
                continue
            assert im.size == (1280, 720)
            bars = [luma(im, box) for box in ((53, 72, 248, 81), (71, 90, 248, 96), (1080, 48, 1180, 56))]
            panels = [luma(im, box) for box in ((28, 28, 276, 112), (1004, 28, 1252, 76), (1004, 608, 1252, 692))]
            samples = {}
            if tick == 2050:
                assert hp[tick] == 4096
                if not args.baseline:
                    health, stamina, battery = bars
                    assert 90 < battery < 140 and 1 <= health/battery <= 1.20, (name, bars)
                    assert 85 < stamina < health
            if name == "damage":
                assert hp[tick] == HP[tick]
                pct = max(1, (100*hp[tick]+2048)//4096)
                hue = "red" if pct <= 25 else "amber" if pct <= 50 else "cyan"
                samples["hp"] = (rgb(im, (48, 72, 50, 81)), hue)
                samples["percent"] = (rgb(im, (215, 43, 265, 63), .035), hue)
                if pct <= 50:
                    samples["ecg"] = (rgb(im, (68, 43, 199, 62), .035), hue)
            if name == "sprint":
                hue = {2270: "amber", 2320: "red", 2360: "red",
                       2410: "red", 2440: "amber"}.get(tick, "cyan")
                samples["stamina"] = (rgb(im, (69, 91, 75, 95)), "empty" if tick == 2360 else hue)
                samples["icon"] = (rgb(im, (41, 86, 59, 101), .035), hue)
            if name == "timers":
                for key, index, y, normal in (("infection", 14, 112, "amber"), ("air", 18, 149, "blue")):
                    left, cap = traces[tick][index:index+2]
                    pct = (left*100 + cap-1)//cap
                    assert pct == {2100: 39 if key == "infection" else 80, 2143: 26, 2173: 25}[tick]
                    hue = "red" if pct <= 25 else normal
                    samples[key] = (rgb(im, (49, y+11, 65, y+20)), hue)
                    samples[key+"_percent"] = (rgb(im, (209, y-9, 263, y+8), .035), hue)
            if not args.baseline:
                for key, (sample, hue) in samples.items():
                    assert matches(sample, hue), (name, tick, key, sample, hue)
            yield [name, tick, hp[tick], *bars, *panels,
                   " ".join(f"{key}={r}/{g}/{b}" for key, ((r, g, b), _) in samples.items())]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", choices=["vulkan", "direct3d12"], default="vulkan")
    parser.add_argument("--jobs", type=int, default=3)
    parser.add_argument("--read", action="store_true")
    parser.add_argument("--baseline", action="store_true")
    args = parser.parse_args()
    args.exe, args.cue = args.exe.resolve(strict=True), args.cue.resolve(strict=True)
    if not args.read:
        args.out.mkdir()
        with ThreadPoolExecutor(args.jobs) as pool:
            list(pool.map(lambda name: capture(args, name), CASES))
    rows = [row for name in CASES for row in verify(args, name)]
    with (args.out/"gauges.csv").open("w", newline="", encoding="utf-8") as file:
        writer = csv.writer(file, lineterminator="\n")
        writer.writerow("case tick hp health_Y stamina_Y battery_Y vitals_panel_Y light_panel_Y weapon_panel_Y samples".split())
        writer.writerows(rows)
    print(args.driver, len(rows), "captures", "baseline" if args.baseline else "passed")


if __name__ == "__main__":
    main()
