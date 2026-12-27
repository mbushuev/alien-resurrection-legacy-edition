"""Private NTSC-U HUD checks. Use fresh output directories and Python with Pillow."""
import argparse
import csv
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess

from PIL import Image
from check_campaign_hud import section_catalog, fixture


def run(args, folder, section, profile, end, shots, extra=()):
    folder.mkdir(parents=True)
    opts, *_ = fixture(section)
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", profile,
           "--loc", "ru", "--renderer", "hw", "--gpu-driver", args.driver, "--scale", "2",
           "--trace-controls", "--frames", str(end), *opts, *extra]
    for tick in shots:
        cmd.extend(["--shot", f"{tick}:{tick}.png"])
    with (folder / "run.log").open("xb") as log:
        subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, cwd=folder, timeout=300, check=True)
    assert all((folder / f"{tick}.png").is_file() for tick in shots), folder


def read(folder, driver, end):
    lines = (folder / "run.log").read_text(encoding="utf-8", errors="replace").splitlines()
    for key in ("SLUS-00633", f"GPU device: {driver}, hardware renderer", f"reached frame limit {end}"):
        assert any(key in line for line in lines), (folder, key)

    def tagged(tag):
        for line in lines:
            if line.startswith("[I " + tag):
                yield tuple(map(int, line.split("] ", 1)[1].split()))

    hud = {row[0]: row for row in tagged("hud")}
    vital = list(tagged("vital"))
    assert len(hud) == end and vital, folder
    return hud, vital


def check_overlay(hud, vital):
    active = []
    for v in vital:
        tick, _, item, infected, left, cap, air, oxygen, tank, clock, tracker, blips, phase, sweep, remaining, total, slide, wheel = v[:18]
        h = hud[tick]
        if not h[-1]:
            assert not (tracker or total or (len(v) > 18 and v[19])), v
            continue
        assert bool(item) == bool(tracker), v
        if tracker:
            assert 0 <= blips <= 16 and phase == sweep == clock // 6, v
        player = h[4] & 0x1fffff
        assert (remaining, total) == ((left, cap) if infected == player + 338 else (0, 0)), v
        if len(v) > 18:
            assert v[18:] == ((oxygen, tank) if air == player + 340 else (0, 0)), v
        active.append(v)
    assert active
    return active


def survey(args, sections):
    def launch(case):
        level, sector = map(int, case[7:].split("."))
        tick = {(11, 1): 2920, (1, 4): 2660}.get((level, sector), 2050 if sector == 1 else 1650)
        for tag, profile in (("orig", "vanilla"), ("hd", "modern")):
            run(args, args.out / tag / case, case, profile, 3100, [tick])

    with ThreadPoolExecutor(args.jobs) as pool:
        list(pool.map(launch, sections))
    compare(args.out, args.driver, sections)


def compare(root, driver, sections):
    rows = []
    for case in sections:
        level, sector = map(int, case[7:].split("."))
        stock, traces = read(root / "orig" / case, driver, 3100)
        base = [v for v in traces if stock[v[0]][2:4] == (level, sector)
                and stock[v[0]][4] != 1103452 and v[0] >= 1450]
        hd, samples = read(root / "hd" / case, driver, 3100)
        active = check_overlay(hd, samples)
        assert base and all(hd[v[0]][2:4] == (level, sector) for v in active), case
        # The executable dispatches the tracker on a nonzero signed item count.
        # Independently check the original ping counter in each started room.
        owned = any(v[2] for v in base)
        assert owned == any(v[9] for v in base) == any(v[10] for v in active), case
        shots = list((root / "hd" / case).glob("*.png"))
        assert len(shots) == 1
        tick = int(shots[0].stem)
        assert (root / "orig" / case / shots[0].name).is_file()
        assert hd[tick][-1], (case, "shot before gameplay", tick)
        with Image.open(shots[0]) as im:
            assert im.size == (853, 480)
            peak = max(min(im.getpixel((x, y))[:3]) for x in range(70, 73) for y in range(415, 418))
        if owned:
            assert peak >= 100, (case, "no player marker", peak)
        rows.append([case, int(owned), len(active), sum(v[10] for v in active),
                     max(v[11] for v in active), len({v[13] for v in active if v[10]}),
                     sum(bool(v[15]) for v in active), tick, peak])
    with (root / "sections.csv").open("x", encoding="utf-8", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow(["case", "stock_tracker", "live_ticks", "hd_tracker_ticks", "max_contacts",
                         "scan_phases", "infection_ticks", "capture_tick", "center_min_rgb_peak"])
        writer.writerows(rows)
    print("Sections", len(rows), "with tracker", sum(r[1] for r in rows),
          "active ticks", sum(r[2] for r in rows), "tracker ticks", sum(r[3] for r in rows))

# Only the following state transitions are forced in the disposable test game.
# Enemies, panel registration, sounds, treatment and scanning still run on disc code.
ITEM = ["--poke", "1650:11bd06:ffff:2", "--poke", "1650:10c574:1:1"]
CASES = {
    "infection": ("8.4", 3950, [1750, 2130, 2600, 3100, 3800, 3940], []),
    "classic": ("8.4", 3350, [1750, 2650, 3100], ["--classic-hud", "--no-hd-text"]),
    "treatment": ("8.4", 6000, [2790, 2960, 2990, 3300, 3720, 4300, 4650, 5050, 5600],
                  ["--poke", "2670:11bcbc:90000101:4", "--poke", "2670:11bd02:1:2",
                   "--press", "2980:quick_item:5"]),
    "expiry": ("8.4", 3270, [2600, 2708, 2820, 3040, 3053, 3060, 3190],
               ["--poke", "2700:10d62a:386:2", "--poke", "3030:10d62a:18:2"]),
    "restore": ("8.4", 3350, [2780, 2950, 3150, 3210, 3300],
                ["--save-state", "2780:in.state", "--load-state", "3160:in.state"]),
    "air": ("9.3", 3110, [1650, 1800, 2020, 2100, 2300, 3000],
            ["--poke", "2060:10d62a:5a0:2", "--poke", "2060:941fc:e10:4",
             "--poke", "2060:10c57c:10d62a:4", "--poke", "2220:10c57c:0:4"]),
    "tracker": ("6.1", 2600, [*range(2070, 2116, 5), 2196, 2258, 2400],
                ["--poke", "2190:11bd06:0:2", "--poke", "2250:11bd06:ffff:2"]),
    "contact": ("6.4", 2250, [1650, 1820, 1860, 1910, 1950, 1990, 2100], []),
    "native": ("6.4", 2250, [1650, 1820, 1860, 1910, 1950, 1990, 2100],
               ["--classic-hud", "--no-hd-text"]),
    "deploy": ("8.4", 3400, [1640, 1651, 1653, 1655, 1690, 1750, 1800, 2320, 2650, 2800, 3200], ITEM),
    "group": ("9.8", 1910, [1590, 1603, 1610, 1650, 1720], []),
    "narrow": ("6.1", 2700, [2060, 2150, 2220, 2520], ["--aspect", "4:3"]),
}


def verify(folder, name, driver):
    _, end, _, _ = CASES[name]
    hud, vital = read(folder, driver, end)
    if name in ("classic", "native"):
        assert not any(v[10] for v in vital)
        return
    if name == "restore":
        resets = [i for i in range(1, len(vital)) if vital[i][0] < vital[i-1][0]]
        assert len(resets) == 1
        before, after = vital[:resets[0]], vital[resets[0]:]
        assert before[-1][14] < after[8][14] and after[8][0] < 2800
        # The load rewinds g_frame, so only compare the last visit to each tick.
        vital = list({v[0]: v for v in vital}.values())
    active = check_overlay(hud, vital)
    v = {row[0]: row for row in vital}
    if name == "infection":
        assert v[1750][15] == 0 and v[3100][14:16] == (3093, 3600)
        assert v[2600][14] > v[3100][14] > v[3800][14] > 0
    if name == "treatment":
        assert v[2980][15] and not any(r[3] for r in vital if 2980 < r[0] <= 3700)
        assert not any(r[15] for r in active if 2980 < r[0] <= 3700)
        assert not v[4243][15] and v[4244][3] and v[4650][15] == 3600
    if name == "expiry":
        assert v[3053][14] == 1 and not v[3054][15]
    if name == "air":
        assert v[1650][18] > v[2100][18] > v[2300][18] > 0
        assert v[2100][15] and not v[2300][15]
    if name == "tracker":
        assert {r[13] for r in active if r[10]} == set(range(8))
        assert not v[2191][10] and v[2258][10]
    if name == "deploy":
        assert not v[1640][10] and v[1651][10] and v[1651][16] == 72
        assert 0 < v[1655][16] < 80 and v[1690][16] == 0
    if name == "group":
        assert max(r[11] for r in active) >= 4
    if name in ("contact", "deploy"):
        assert any(r[11] for r in active)
    if name == "narrow":
        assert all(r[10] for r in active)
    print(name, "live", len(active), "contacts", sum(r[11] > 0 for r in active))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--driver", choices=("vulkan", "direct3d12"), default="vulkan")
    parser.add_argument("--sections", action="store_true")
    parser.add_argument("--cases", choices=CASES, nargs="+")
    args = parser.parse_args()
    args.exe, args.cue = args.exe.resolve(strict=True), args.cue.resolve(strict=True)
    args.out.mkdir()
    if args.sections:
        sections = [case for case, _, live in section_catalog(args.cue) if live]
        assert len(sections) == 75
        survey(args, sections)
        return

    def launch(name):
        section, end, shots, extra = CASES[name]
        run(args, args.out / name, "section" + section, "modern", end, shots, extra)
        verify(args.out / name, name, args.driver)

    with ThreadPoolExecutor(args.jobs) as pool:
        list(pool.map(launch, args.cases or CASES))


if __name__ == "__main__":
    main()
