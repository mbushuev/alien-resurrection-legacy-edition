"""Measure real guest page flips separately from host refreshes on the US disc."""
import argparse
import subprocess
from pathlib import Path


def capture(args):
    folder = args.out
    folder.mkdir()
    cmd = [args.exe.resolve(), "--disc", args.cue.resolve(), "--save-dir", ".", "--no-launcher",
           "--profile", args.profile, "--skip-intro", "--trace-game", "--trace-av",
           "--trace-perf", "--show-fps", "--renderer", "hw", "--gpu-driver", args.driver,
           "--frames", str(args.frames), "--scale", str(args.scale)]
    cmd += ["--trace-hud-layout", "--window-test" if args.window else "--headless"]
    if args.profile == "modern":
        cmd += ["--loc", "ru", "--msaa", "4", "--texture-filter", "mmpx4",
                "--mipmaps", "--anisotropy", "16", "--scaler", "lanczos"]
    for shot in args.shots:
        cmd += ["--shot", f"{shot}:{shot}.png"]
    if args.fixture:
        cmd += ["--hd-textures", "--pgxp-depth", "--pgxp-cpu", "--pgxp-cull",
                "--texture-cache", "--true-color", "--aspect", "16:9"]
    cmd += args.extra
    with (folder/"run.log").open("xb") as stream:
        subprocess.run(cmd, cwd=folder, stdout=stream, stderr=subprocess.STDOUT,
                       check=True, timeout=600)
    assert f"reached frame limit {args.frames}" in (folder/"run.log").read_text(errors="replace")


def report(folder, check=False):
    """Count only distinct flips and completed extra geometry passes."""
    import math
    import statistics

    rows, flips, fields, pace = {}, {}, set(), {}
    motion = {}
    with (folder / "run.log").open(encoding="utf-8", errors="replace") as stream:
        for line in stream:
            tag, sep, values = line.partition("] ")
            if not sep or tag.rstrip() not in ("[I game", "[I av", "[I field", "[I pace"):
                continue
            values = values.split()
            f = int(values[0])
            if tag.rstrip() == "[I field":
                assert 0 < float(values[1]) < 1 and int(values[2]) > 0
                assert f not in fields
                fields.add(f)
                if len(values) >= 6:
                    motion[f] = tuple(map(int, values[3:6]))
            elif tag.rstrip() == "[I av":
                flips[f] = int(values[1])
            elif tag.rstrip() == "[I pace":
                pace[f] = int(values[1])
            else:
                rows[f] = tuple(map(int, values))

    def mode(row):
        if row[2]:
            return f"demo {row[6]}.{row[7]}"
        if 30 <= row[6] < 34 and row[8] and row[4] > 45:
            return f"title {row[6]}"
        return "other"

    def seconds(a, b):
        if pace:
            return (pace[b] - pace[a]) * 1e-6
        return (b - a) / 59.94

    print(folder.name, "wall time" if pace else "per 59.94 fields (untimed)")
    spans, run = [], []
    for frame in sorted(rows.keys() & flips.keys()):
        if pace and frame not in pace:
            continue
        if not run or frame != run[-1]+1 or mode(rows[frame]) != mode(rows[run[-1]]):
            run = []
            spans.append(run)
        run.append(frame)
    seen = set()
    for frames in spans:
        a, b = frames[0], frames[-1]
        name = mode(rows[a])
        if name == "other" or b - a < 60:
            continue
        duration = seconds(a, b)
        count = flips[b] - flips[a]
        extra = fields.intersection(frames[1:])
        assert all(flips[f] == flips[f-1] for f in extra), "double counted a native flip"
        rendered = [f for f in frames[1:] if f in extra or flips[f] != flips[f-1]]
        intervals = sorted(1000*seconds(x, y) for x, y in zip(rendered, rendered[1:]))
        if not intervals:
            continue
        p99 = intervals[math.ceil(0.99*len(intervals))-1]
        rate = len(rendered)/duration
        print(f"{name} {a}..{b}  {duration:.3f}s  through update {rows[b][4]}  "
              f"guest {count/duration:.2f} + {len(extra)} redraws = {rate:.2f} fps  "
              f"median/p99 {statistics.median(intervals):.2f}/{p99:.2f} ms")
        if extra and motion:
            counts = [sum(motion[f][i] > 0 for f in extra) for i in range(3)]
            print(f"  moving geometry beyond camera, fields with world/gun/effects "
                  f"{counts[0]}/{counts[1]}/{counts[2]} of {len(extra)}")
        seen.add(name)
        if check:
            assert rate > 55, (name, rate)
            if name == "demo 9.1":
                fight = [motion[f] for f in sorted(extra) if 3290 <= f < 3330 and f in motion]
                assert len(fight) >= 20 and sum(w > 50 and g > 50 for w, g, _ in fight) >= 16, \
                    "dual-pistol replay lost its independent world or weapon animation"
                assert rows[b][4] == 714 and b-a == 1997
                assert tuple(v // 4096 for v in rows[b][11:14]) == (1725, 54, 1188)
            if name == "demo 8.5" and b < max(rows) - 1:
                assert rows[b][4] == 406 and b-a == 1288
    if check:
        assert {"title 30", "demo 9.1"} <= seen, seen


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for key in ["exe", "cue", "out"]:
        p.add_argument(key, type=Path)
    p.add_argument("--scale", type=int, default=5)
    p.add_argument("--driver", default="vulkan")
    p.add_argument("--profile", default="modern")
    p.add_argument("--frames", type=int, default=5300)
    p.add_argument("--shots", type=int, nargs="+", default=[])
    p.add_argument("--window", action="store_true")
    p.add_argument("--fixture", action="store_true", help="use the 16:9 HD/depth test settings")
    p.add_argument("--check", action="store_true", help="check the first full Legacy demo")
    args, args.extra = p.parse_known_args()
    capture(args)
    report(args.out, args.check)
