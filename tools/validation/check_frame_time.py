"""Private Legacy 5x checks. Use copied USA save states in a new directory."""
import argparse
import csv
from math import ceil
from pathlib import Path
import statistics
import struct
import subprocess


def launch(args, options):
    args.out.mkdir()
    driver = getattr(args, "driver", None) or "vulkan"
    mode = "--window-test" if args.window else "--headless"
    cmd = [args.exe, "--disc", args.cue, mode, "--save-dir", ".", "--profile", "legacy",
           "--skip-intro", "--trace-perf", "--aspect", "16:9", "--renderer", "hw", "--gpu-driver", driver,
           "--scale", "5", "--msaa", "4", "--texture-cache", "--texture-filter", "mmpx4",
           "--mipmaps", "--anisotropy", "16", "--scaler", "lanczos", "--fmv-scaler", "lanczos",
           "--hd-textures", "--pgxp-cpu", "--pgxp-cull", "--true-color", "--textures", args.textures]
    if getattr(args, "modern", False):
        cmd.extend(["--modern-controls", "--loc", "ru", "--modern-lighting"])
    if getattr(args, "path_tracing", False):
        cmd.append("--path-tracing")
        if getattr(args, "shadow_maps", False):
            cmd.append("--no-path-shadows")
    if getattr(args, "torch", False):
        cmd.append("--force-flashlight")
    if getattr(args, "full_depth", False):
        cmd.append("--pgxp-depth")
    path = args.out / "run.log"
    with path.open("xb") as log:
        subprocess.run(cmd + options, cwd=args.out, stdout=log, stderr=subprocess.STDOUT,
                       timeout=240, check=True)
    lines = path.read_text(encoding="utf-8", errors="replace").splitlines()
    if args.state and not any(l.startswith("[I state] loaded ") for l in lines):
        raise ValueError("State failed to load")
    return lines


def rows(lines, tag, first, stop):
    result = []
    prefix = f"[I {tag:5}] "
    for line in lines:
        if line.startswith(prefix):
            row = tuple(map(int, line[len(prefix):].split()))
            if first <= row[0] < stop:
                result.append(row)
    if [r[0] for r in result] != list(range(first, stop)):
        raise ValueError(f"{tag} needs a continuous frame range")
    return result


def window_timings(lines, dest, first=2200, stop=3140):
    """CPU-side intervals in microseconds. Older comparison builds lack present."""
    if not any(line.startswith("[I present] ") for line in lines):
        return
    stages = rows(lines, "present", first, stop)
    perf = rows(lines, "perf", first, stop)
    clock = rows(lines, "pace", first - 1, stop)
    with (dest / "present.csv").open("x", newline="") as stream:
        writer = csv.writer(stream, lineterminator="\n")
        writer.writerow("tick interval_us host_us total_present_us prepare_us lighting_us "
                        "scene_submit_us acquire_us display_us submit_us fence_us".split())
        for i, stage in enumerate(stages):
            elapsed = clock[i + 1][1] - clock[i][1]
            writer.writerow([stage[0], elapsed, *perf[i][1:3], *stage[1:]])


def percentile(values, p):
    return sorted(values)[ceil(len(values) * p / 100) - 1]


def report(lines, first=2200, stop=3140):
    perf = rows(lines, "perf", first, stop)
    av = rows(lines, "av", first, stop)
    ticks = rows(lines, "pace", first, stop)
    spans = [b[1] - a[1] for a, b in zip(ticks, ticks[1:])]
    cost = [r[1] + r[2] for r in perf]
    if min(spans) < 0 or min(r[3] for r in av) < 0 or sum(spans) == 0:
        raise ValueError("Expected paced output with a valid audio device")
    flips = av[-1][1] - av[0][1]
    # A queue snapshot excludes new chunks mixed during the next frame.
    # This flags tight margins, it cannot count actual device underruns.
    short = sum((span - 1000) * 44100 > a[3] * 1000000 for span, a in zip(spans, av))
    return dict(count=len(cost), flips=flips, fps=round(flips * 1e6 / sum(spans), 3),
                work_median_us=round(statistics.median(cost)), work_p95_us=percentile(cost, 95),
                work_peak_us=max(cost), over_budget=sum(x * 33868800 > 566107000000 for x in cost),
                interval_p95_us=percentile(spans, 95), interval_peak_us=max(spans),
                gaps_over_25ms=sum(t > 25000 for t in spans), passes=sum(r[4] for r in perf),
                draws=sum(r[5] for r in perf), min_audio_frames=min(r[3] for r in av),
                dropped_samples=av[-1][4] - av[0][4], short_queue_intervals=short)


def marking(args):
    """L01S01, frame 19799. Keep only the numeric measurements in Git."""
    from PIL import Image, ImageChops
    if not args.state:
        raise ValueError("The ladder view needs the private 19799 save")
    opts = ["--load-state", f"800:{args.state}", "--frames", "19855", "--trace-pgxp",
            "--mouse", "19820:15:2:0", "--mouse", "19835:15:-2:0"]
    for frame in range(19821, 19854):
        opts += ["--shot", f"{frame}:{frame}.png"]
    lines = launch(args, opts)
    meshes = rows(lines, "mesh", 19821, 19854)
    if not meshes[0][1] or len({row[1:] for row in meshes}) != 1:
        raise ValueError("Moving viewmodel on a fixed idle mesh")

    def pixels(image):
        if hasattr(image, "get_flattened_data"):
            return image.get_flattened_data()
        return image.getdata()

    yellow, gun, previous = [], [], None
    for frame in range(19821, 19854):
        with Image.open(args.out / f"{frame}.png") as im:
            if im.size != (2133, 1200):
                raise ValueError("Expected 5x widescreen output")
            tile = im.crop((680, 250, 1240, 640))
            yellow.append(sum(r > 45 and r > 1.3*g and 4*b < r for r, g, b in pixels(tile)))
            pistol = im.crop((1540, 945, 1710, 1190))
        if previous is not None:
            diff = ImageChops.difference(pistol, previous)
            gun.append(sum(max(rgb) > 8 for rgb in pixels(diff)))
        previous = pistol
    if min(yellow) < 51000 or max(yellow) > 56000 or statistics.median(gun) > 100:
        raise ValueError((yellow, gun))
    return dict(mark_min=min(yellow), mark_max=max(yellow),
                gun_median=statistics.median(gun), gun_peak=max(gun), mesh_frames=len(meshes))


def measure_sweep(directory):
    """Use the same screen landmarks on both builds, independent of the depth buffer."""
    import cv2
    import numpy as np
    # Inner regions only. Avoid the moving world at the silhouette.
    boxes = [(1405, 899, 1487, 987), (1515, 934, 1675, 990), (1560, 1015, 1710, 1106),
             (1753, 1115, 1878, 1155), (1530, 1107, 1662, 1186), (1435, 1020, 1496, 1049)]
    # The shot sees the previous submission. The measured landmarks
    # already include that offset. 0/1 are the broad faces, 2/3 are
    # the narrow inner faces. Keep the two upper bands separate.
    landmarks = {}
    with Path(__file__).with_name("ladder_sweep.csv").open(newline="") as stream:
        for f, side, *points in list(csv.reader(stream))[1:]:
            landmarks[int(f), int(side)] = np.float32(points).reshape(4, 2)
    target = np.float32([[0, 0], [39, 0], [0, 599], [39, 599]])
    sides, changes, previous = [[], [], [], []], [], None
    for f in range(19812, 19876):
        im = cv2.imread(str(directory / f"{f}.png"))
        if im is None or im.shape[:2] != (1200, 2133):
            raise ValueError(f"Missing or wrong size at {f}")
        for side in range(4):
            if (f, side) in landmarks:
                # Warp only for measurement. Each strip moves across the screen.
                matrix = cv2.getPerspectiveTransform(landmarks[f, side], target)
                tile = cv2.warpPerspective(im[:, :, 2], matrix, (40, 600))
                sides[side].append((tile[12:95, 5:35].mean(), tile[99:130, 5:35].mean()))
        gun = np.concatenate([im[y:t, x:r].reshape(-1, 3) for x, y, r, t in boxes])
        if previous is not None:
            changes.append(int((cv2.absdiff(gun, previous).max(axis=1) > 8).sum()))
        previous = gun
    if any(len(side) != 10 or np.min(side) < 10 for side in sides):
        raise ValueError("Incomplete or blank ladder sample")
    left, right, inner_l, inner_r = [float(np.abs(np.diff(side, axis=0)).max()) for side in sides]
    return dict(pistol_median=statistics.median(changes), pistol_peak=max(changes),
                left_peak=round(left, 2), right_peak=round(right, 2),
                inner_left_peak=round(inner_l, 2), inner_right_peak=round(inner_r, 2))


def sweep(args):
    if not args.state:
        raise ValueError("The yaw sweep needs the private 19799 save")
    opts = ["--load-state", f"800:{args.state}", "--frames", "19890", "--trace-pgxp",
            "--mouse", "19815:18:4:0", "--mouse", "19833:34:-4:0", "--mouse", "19867:18:4:0"]
    for f in range(19812, 19876):
        opts += ["--shot", f"{f}:{f}.png"]
    launch(args, opts)
    result = measure_sweep(args.out)
    if result["pistol_peak"] > 20 or max(result["left_peak"], result["right_peak"]) > 4:
        raise ValueError(result)
    if max(result["inner_left_peak"], result["inner_right_peak"]) > 1.5:
        raise ValueError(result)
    return result


def blood(args):
    """Track red coverage in the USA 41536 save while yaw reverses twice."""
    import cv2
    import numpy as np
    if not args.state:
        raise ValueError("The blood view needs the private 41536 save")
    opts = ["--load-state", f"800:{args.state}", "--frames", "41626", "--trace-pgxp",
            "--mouse", "41551:18:4:0", "--mouse", "41569:34:-4:0", "--mouse", "41603:18:4:0"]
    frames = range(41548, 41612)
    for f in frames:
        opts += ["--shot", f"{f}:{f}.png"]
    launch(args, opts)
    area = []
    for f in frames:
        im = cv2.imread(str(args.out / f"{f}.png"))
        if im is None or im.shape[:2] != (1200, 2133):
            raise ValueError(f"Missing or wrong size at {f}")
        blue, green, red = cv2.split(im.astype(np.int16))
        mask = (red > 30) & (red * 20 > green * 33) & (red * 5 > blue * 8)
        area.append(int(mask.sum()))
    result = dict(red_min=min(area), red_max=max(area), peak_change=int(max(abs(np.diff(area)))))
    if min(area) < 145000 or max(area) > 170000 or result["peak_change"] > 8000:
        raise ValueError(result)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "textures", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("route", choices=("arrow", "sweep", "blood", "pan", "1.1", "7.8", "7.9", "8.4"))
    parser.add_argument("--state", type=Path, help="19799 for ladder, 41536 for blood or 2170 from a matching section")
    parser.add_argument("--path-tracing", action="store_true")
    parser.add_argument("--shadow-maps", action="store_true", help="Use Shadow Maps for direct lighting with --path-tracing")
    parser.add_argument("--full-depth", action="store_true", help="Enable full PGXP depth alongside world depth")
    parser.add_argument("--modern", action="store_true", help="Enable modern controls, HUD, Russian text and lighting")
    parser.add_argument("--torch", action="store_true", help="Force full light with shadows for repeatable rendering load")
    parser.add_argument("--window", action="store_true",
                        help="Measure the actual Vulkan swapchain and silent SDL output stream")
    parser.add_argument("--save-lead", action="store_true", help="Save a private lead-in for repeated tests")
    args = parser.parse_args()
    for key in ("exe", "cue", "textures", "state"):
        value = getattr(args, key)
        if value:
            setattr(args, key, value.resolve(strict=True))
    if args.window and args.route in ("arrow", "sweep", "blood"):
        parser.error("Use headless capture for visual checks")
    if args.route == "pan":
        if not args.state:
            parser.error("pan requires a local --state")
        data = args.state.read_bytes()
        offset = data.rfind(b"HOST")
        if offset < 0 or data[offset+12:offset+16] != b"TIME":
            raise ValueError("Missing state time")
        start, = struct.unpack_from("<q", data, offset+4)
        opts = ["--trace-av", "--load-state", f"800:{args.state}", "--frames", str(start+420),
                "--mouse", f"{start+42}:170:6:0", "--mouse", f"{start+227}:170:-6:0"]
        if not args.window:
            opts.append("--pace-test")
        lines = launch(args, opts)
        if args.path_tracing and not any(l.startswith("[I path ] section ") and " rooms " in l for l in lines):
            raise ValueError("Section was not loaded")
        result = report(lines, start+30, start+420)
    elif args.route == "arrow":
        result = marking(args)
    elif args.route == "blood":
        result = blood(args)
    elif args.route == "sweep":
        result = sweep(args)
    else:
        level, section = map(int, args.route.split("."))
        dest = f"{section*256+level:x}:2"
        opts = ["--trace-av", "--frames", "3140", "--press", "865:cross:8",
                "--poke", "874:a4612:"+dest, "--poke", "874:96bbe:"+dest, "--press", "1920:cross:6",
                "--stick", "2300:1000:128:0:128:128", "--press", "2890:r2:6"]
        if not args.window:
            opts += ["--pace-test"]
        if args.state:
            opts += ["--load-state", f"800:{args.state}"]
        if args.save_lead:
            opts += ["--save-state", "2170:lead.state"]
        lines = launch(args, opts)
        result = report(lines)
        if args.window:
            window_timings(lines, args.out)
    with (args.out / "summary.csv").open("x", newline="") as out:
        writer = csv.DictWriter(out, fieldnames=result, lineterminator="\n")
        writer.writeheader()
        writer.writerow(result)
    print(result)


if __name__ == "__main__":
    main()
