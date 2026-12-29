"""Check AURIGA outputs or build a local wipe comparison from two capture folders."""
import argparse
import csv
import hashlib
import html
import json
from pathlib import Path
from itertools import groupby
from math import ceil
import os

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("run", type=Path)
parser.add_argument("--compare", type=Path)
parser.add_argument("--html", type=Path)
parser.add_argument("--identical", action="store_true")
parser.add_argument("--require-fullscreen", action="store_true", help="Reject windowed or legacy timing reports")
parser.add_argument("--require-output", choices=("sdr", "scrgb", "pq"),
                    help="Check the actual presentation mode, including fallback")
args = parser.parse_args()


def require(ok, error):
    if not ok:
        raise SystemExit(error)


def verify(folder):
    report = json.loads((folder / "report.json").read_text(encoding="utf-8"))
    require(report["complete"] and report["consistent_output"], "Incomplete or resized pass")
    if report.get("output"):
        print("Display at finish", report["output"])
    if args.require_fullscreen:
        require(report["mode"] == "paced" and report.get("fullscreen"), "Expected fullscreen benchmark")
    if report["mode"] == "capture":
        names = sorted(p.name for p in folder.glob("*.png"))
        require(names and len(names) == report["captures"], "Missing captures")
        for name in names:
            with (folder / name).open("rb") as f:
                require(f.read(8) == b"\x89PNG\r\n\x1a\n", f"Bad PNG {name}")
                f.seek(-12, 2)
                require(f.read(8) == b"\0\0\0\0IEND", f"Truncated PNG {name}")
        print(folder, len(names), "captures")
        return report, names

    with (folder / "frames.csv").open(encoding="utf-8", newline="") as f:
        frames = list(csv.DictReader(f))
    require(frames and not report["captures"], "Empty or mixed benchmark")
    require(all((int(f["width"]), int(f["height"])) == (report["width"], report["height"])
                for f in frames), "Output size changed")
    if report["route"] in ("auriga-stress-v2", "auriga-stress-v3"):
        expected = [("0101", "arrival", 239), ("0101", "leap", 60), ("0101", "ceiling", 180),
                    ("0101", "pursuit", 120), ("0201", "gantry", 419), ("0201", "blast", 240)]
        require([(section, name, len(list(group))) for (section, name), group in
                 groupby(frames, lambda f: (f["section"], f["scene"]))] == expected,
                "Unexpected stress sections or scene lengths")
    for a, b in zip(frames, frames[1:]):
        require(int(a["end_us"]) < int(b["end_us"]), "Timer did not increase")
        if a["section"] == b["section"]:
            require(int(b["tick"]) - int(a["tick"]) == 1, "Nonconsecutive tick")
            require(int(b["frame"]) - int(a["frame"]) == 1, "Skipped refresh")
    groups = [("total", frames)] + [(k, list(g)) for k, g in groupby(frames, lambda f: f["scene"])]
    require(len(groups) == len(report["results"]), "Missing scene")
    for (key, group), entry in zip(groups, report["results"]):
        times = sorted(int(f["interval_us"]) for f in group)
        require(key == entry["scene"] and len(times) == entry["samples"], key + " count")
        require(abs(len(times) * 1e6 / sum(times) - entry["fps"]) < .01, key + " FPS")
        for pct in (50, 90, 95, 99, 99.9):
            field = "p" + str(pct).replace(".", "") + "_ms"
            index = ceil(len(times) * (pct / 100)) - 1
            require(abs(entry[field] - times[index] / 1000) < .0011, key + " " + field)
    print(folder, len(frames), "intervals", report["results"][0]["fps"], "FPS")
    return report, [(row["section"], row["scene"], row["tick"]) for row in frames]


first, keys = verify(args.run)
if args.require_output:
    selected = {"sdr": "SDR", "scrgb": "scRGB", "pq": "HDR10 PQ"}[args.require_output]
    active = first.get("output") or {}
    require(active.get("composition") == selected, f"Expected {selected}, got {active}")
    if args.require_output != "sdr":
        require(active.get("window_hdr"), "HDR not enabled on the window")
if args.compare:
    second, other = verify(args.compare)
    require(keys == other and all(first[k] == second[k] for k in ("view", "route", "mode")),
            "Mismatched routes")
    if first["mode"] == "paced":
        if first.get("output") != second.get("output"):
            print("Changed output", first.get("output"), "->", second.get("output"))
        for setting in ("device", "driver", "backend", "fullscreen", "width", "height", "refresh_hz",
                        "vsync", "scale", "msaa", "af", "texture_filter", "path_tracing", "reflections",
                        "shadows", "path_shadows", "extra_lights", "flashlight_cues", "contrast", "lens_flares", "color"):
            if first.get(setting) != second.get(setting):
                print("Changed", setting, first.get(setting), "->", second.get(setting))
        print("Changes from first to second")
        for a, b in zip(first["results"], second["results"]):
            for field in ("fps", "p50_ms", "p95_ms", "p99_ms", "worst_ms", "over_period_plus_1ms",
                          "mean_host_ms", "mean_main_thread_ms", "peak_cache_kib"):
                diff = b[field] - a[field]
                percent = f"{diff/a[field]:+.1%}" if a[field] else "n/a"
                print(f"{a['scene']:<12} {field:<23} {diff:+.4f}   {percent}")
    if first["mode"] == "capture":
        def digest(path):
            return hashlib.sha256(path.read_bytes()).digest()
        diff = [k for k in keys if digest(args.run/k) != digest(args.compare/k)]
        print(len(diff), "different files")
        require(not args.identical or not diff, "First mismatch " + str(diff[:1]))
    if args.html:
        require(first["mode"] == "capture", "Use capture folders for visual comparison")
        def loc(path):
            return html.escape(Path(os.path.relpath(path, args.html.parent)).as_posix(), quote=True)
        with args.html.open("x", encoding="utf-8") as out:
            out.write("""<!doctype html><meta charset=utf-8><title>AURIGA · A/B</title>
<style>body{background:#070c10;color:#e4f4f3;font:16px system-ui;max-width:1340px;margin:3vw auto}
header{position:sticky;top:0;background:#070c10;padding:18px 0;z-index:2}input{width:55%;accent-color:#6df0cc}
figure{margin:0 0 30px;position:relative}img{width:100%;display:block}
img+img{position:absolute;left:0;top:0;clip-path:inset(0 0 0 var(--x,50%))}
figcaption{padding:9px;color:#83cbb8}</style>
<header>AURIGA &nbsp; A &nbsp; <input aria-label="Wipe" type=range min=0 max=100 value=50
oninput="document.body.style.setProperty('--x',this.value+'%')"> &nbsp; B</header>""")
            out.write(f"<p>A · {loc(args.run)} &nbsp; B · {loc(args.compare)}</p>")
            for name in keys:
                out.write(f'<figure><img loading="lazy" alt="A" src="{loc(args.run/name)}">'
                          f'<img loading="lazy" alt="B" src="{loc(args.compare/name)}">'
                          f'<figcaption>{html.escape(name)}</figcaption></figure>')
