"""Exercise the US HD panel layout, palettes and scrolling ECG in isolated profiles."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
from statistics import median

from PIL import Image
from check_hud_vitals import CASES, read, run

# Controlled damage, recovery and inventory changes in a stationary room.
# The infection case separately checks damage from live disc code.
HITS = ["--poke", "2170:10d620:c00:2", "--poke", "2320:10d620:300:2",
        "--poke", "2490:10d620:1000:2"]
ITEMS = ["--poke", "2050:11bcbc:10190101:4", "--poke", "2050:11bce4:3:2",
         "--poke", "2050:11bcea:1:2", "--poke", "2050:11bcec:1:2",
         "--poke", "2250:11bce4:0:2"]
RUN = ["--stick", "2010:190:128:0:128:128", "--press", "2010:sprint:190",
       "--press", "2120:flashlight:3"]
LAYOUT = {
    # scenario, level/section, aspect, scale, captures, guest input, expected tint
    "pulse": ("6.1", "16:9", 3, [2040, 2058, 2176, 2230, 2340, 2430, 2500, 2740], HITS, (41, 120, 120)),
    "kit": ("2.1", "4:3", 2, [2010, 2150, 2320], ITEMS, (96, 96, 96)),
    "attack": ("8.4", "16:9", 4, [2650, 2800, 3080], [], (90, 173, 48)),
    "air": ("9.3", "21:9", 3, [1800, 2100, 2300], CASES["air"][3], (126, 132, 41)),
    "sprint": ("6.1", "16:9", 3, [1990, 2130, 2190, 2380, 2600], RUN, (41, 120, 120)),
    "base": ("6.1", "4:3", 1, [2120], [], (41, 120, 120)),
}


def verify(folder, case, driver):
    section, aspect, scale, shots, _, expected = LAYOUT[case]
    hud, vital = read(folder, driver, shots[-1]+10)
    records = (folder/"run.log").read_text(encoding="utf-8", errors="replace").splitlines()
    ecg = [tuple(map(int, line.split("] ", 1)[1].split())) for line in records if line.startswith("[I ecg ")]
    active = [k for k, h in hud.items() if h[-1]]
    assert len(ecg) == len(active) and ecg, case
    pulse = dict(zip(active, ecg))
    assert 0 == ecg[0][1] == ecg[0][3], case
    if case == "pulse":
        assert [row[1] for row in ecg if row[1]] == [1024, 2304, -3328]
        assert pulse[2040][2] == 680 < pulse[2176][2] < pulse[2340][2]
        assert pulse[2040][4] < pulse[2176][4]
        assert pulse[2430][3] > pulse[2500][3] > pulse[2740][3]
        assert pulse[2740][2] < 730
        with Image.open(folder/"2040.png") as a, Image.open(folder/"2058.png") as b:
            # The trace should advance 18 samples during these 18 vblanks.
            def peaks(im):
                return [x for x in range(67, 210) if max(im.getpixel((x, y))[1] for y in range(44, 50)) >= 90]
            old, new = peaks(a), peaks(b)
            # New peaks can enter from the right while old ones leave.
            remaining = [x-22 for x in old if x-22 >= 67]
            assert remaining and new and all(min(abs(x-y) for y in new) <= 2
                                             for x in remaining), (old, new)
    if case == "sprint":
        assert all(row[0] == 4096 and not row[3] for row in ecg)
        assert pulse[1990][2] == 680 < pulse[2190][2] and pulse[2600][2] < 700
    if case == "attack":
        assert any(row[1] > 0 and row[3] and row[2] > 680 for row in ecg)
    traces = {row[0]:row for row in vital}
    results = []
    for tick in shots:
        h = hud[tick]
        assert h[-1] and h[2:4] == tuple(map(int, section.split(".")))
        rgb = tuple((h[12] >> n) & 255 for n in (0, 8, 16))
        assert rgb == expected, (case, tick, rgb)
        with Image.open(folder/f"{tick}.png") as im:
            w, height = im.size
            aw, ah = map(int, aspect.split(":"))
            assert height == scale*240 and abs(w - height*aw/ah) <= 1
            u = height / 720
            edge = round(28*u)
            # Sample inside the health fill and inside the lower bezel gutter.
            def band(y, left=85, right=210):
                return [im.getpixel((x, round(y*u)))[:3] for x in range(round(left*u), round(right*u))]
            fill = tuple(int(median(c)) for c in zip(*band(76, 55, 77)))
            if pulse[tick][0] > 2048:
                assert max(fill) > 125 and all(abs(v/max(fill)-e/max(rgb)) < .38
                                                for v, e in zip(fill, rgb)), (case, tick, fill)
            assert median(max(c) for c in band(101)) < 100, (case, tick)
            # Bright stamina fill with dark clearance on both sides.
            assert max(median(max(c) for c in band(y, 85, 125)) for y in range(91, 96)) > 100, (case, tick)
            assert median(max(c) for c in band(86)) < 70, (case, tick)
            if traces[tick][10] and not traces[tick][16]:
                cx, cy = int(edge + 73.52*u), int(height - edge - 68*u)
                peak = max(min(im.getpixel((x, y))[:3]) for x in range(cx-1, cx+2) for y in range(cy-1, cy+2))
                assert peak > 110, (case, tick, peak)
            results.append((case, tick, w, height, *rgb, *fill, *pulse[tick]))
    print(case, "hits", sum(row[1] > 0 for row in ecg), "peak bpm", max(row[2] for row in ecg)/10)
    return results


def check_stock(args):
    # HD text should not detach the classic ammo and battery digits from
    # their widescreen packet span. Compare just the two HUD regions.
    shots = [2010, 2110, 2160]
    for name in ("classic", "ref"):
        extra = ["--classic-hud", "--scale", "3", *RUN]
        if name == "ref":
            extra.append("--no-hd-text")
        folder = args.out / name
        run(args, folder, "section6.1", "modern", 2170, shots, extra)
        read(folder, args.driver, 2170)
    for tick in shots:
        with Image.open(args.out/"classic"/f"{tick}.png") as a, Image.open(args.out/"ref"/f"{tick}.png") as b:
            assert a.size == b.size == (1280, 720)
            for box in ((1096, 60, 1130, 81), (1117, 626, 1214, 650)):
                digits = a.crop(box)
                assert digits.getextrema()[1][1] > 80 and digits.tobytes() == b.crop(box).tobytes(), (tick, box)
    print("Classic digits match at all three captures")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "cue", "out"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--driver", choices=("vulkan", "direct3d12"), default="vulkan")
    parser.add_argument("--record", action="store_true", help="capture 240 silent gameplay frames at 30 Hz")
    parser.add_argument("--cases", choices=[*LAYOUT, "classic"], nargs="+")
    args = parser.parse_args()
    args.exe, args.cue = args.exe.resolve(strict=True), args.cue.resolve(strict=True)
    args.out.mkdir()

    def launch(case):
        section, aspect, scale, shots, inputs, _ = LAYOUT[case]
        extra = ["--aspect", aspect, "--scale", str(scale), *inputs]
        if args.record and case == "pulse":
            extra.extend(["--record", "2040:240:2:ecg"])
        folder = args.out / case
        run(args, folder, "section"+section, "modern", shots[-1]+10, shots, extra)
        return verify(folder, case, args.driver)

    with ThreadPoolExecutor(args.jobs) as pool, (args.out/"layout.csv").open("x", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow("case tick w h source_r source_g source_b fill_r fill_g fill_b hp lost bpm_x10 impact_x1000 amplitude_x1000 head".split())
        cases = [key for key in (args.cases or LAYOUT) if key != "classic"]
        for rows in pool.map(launch, cases):
            writer.writerows(rows)
    if not args.cases or "classic" in args.cases:
        check_stock(args)


if __name__ == "__main__":
    main()
