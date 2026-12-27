"""Private NTSC-U regression captures for the level-one ladder and floor."""
import argparse
import struct
import subprocess
from pathlib import Path
from concurrent.futures import ThreadPoolExecutor

def capture(args, spec):
    # Name, local state, run length after restore, shots, CLI offsets.
    name, index, length, shots, options = spec
    state = args.states / (f"slot-{index:02}.state" if index else "quicksave.state")
    data = state.read_bytes()
    marker = data.rfind(b"HOST")
    assert marker >= 0 and data[marker+12:marker+16] == b"TIME"
    start, = struct.unpack_from("<q", data, marker+4)
    if name.startswith("assist") and start != 83553:
        raise ValueError("Synthetic aim test requires slot 4 at 83553")
    output = args.out / name
    output.mkdir()
    cmd = [args.exe, "--disc", args.cue, "--headless", "--save-dir", ".", "--profile", "modern",
           "--skip-intro", "--trace-game", "--trace-av", "--trace-lighting", "--trace-perf",
           "--aspect", "16:9", "--renderer", "hw", "--gpu-driver", args.driver,
           "--scale", str(args.scale), "--msaa", "4", "--texture-cache", "--texture-filter", "mmpx4",
           "--mipmaps", "--anisotropy", "16", "--scaler", "lanczos", "--fmv-scaler", "lanczos",
           "--hd-textures", "--pgxp-cpu", "--pgxp-cull", "--true-color", "--pgxp-depth", "--loc", "ru",
           "--load-state", f"800:{state}", "--frames", str(start+length)]
    for k in shots:
        cmd.extend(["--shot", f"{start+k}:{k}.png"])
    for opt in options:
        if opt.startswith("+"):
            offset, rest = opt[1:].split(":", 1)
            opt = f"{start+int(offset)}:{rest}"
        cmd.append(opt)
    with (output/"run.log").open("xb") as log:
        subprocess.run(cmd, stdout=log, stderr=subprocess.STDOUT, cwd=output, timeout=420, check=True)
    text = (output/"run.log").read_text(encoding="utf-8", errors="replace")
    assert "[I state] loaded " in text and f"reached frame limit {start+length}" in text, name
    print(name, start, flush=True)

WALK = ["--stick", "+16:390:128:0:128:128"]
AIM = ["--mouse", "+20:30:6:2", "--mouse", "+60:26:-5:-3"]
TORCH = ["--force-flashlight"]
TURN = ["--mouse", "+16:265:12:0"]
SEAMS = [k for first in (17,113,223) for k in range(first,first+21)]
CASES = {
    **{f"stock{i}": (i, 42, [27], ["--no-modern-lighting"]) for i in range(5)},
    **{f"low{i}": (i, 42, [27], ["--no-contrast-lighting"]) for i in range(5)},
    # Slot 04, NTSC-U. Displace the native aiming coordinates in RAM once.
    **{f"assist{i}": (4, 56, range(20, 32), ["--poke", "+20:a874c:005a00fb:4",
                       "--trace-hud-layout", "--crosshair", str(i)]) for i in (0,1)},
    **{f"style{i}": (4, 55, [36], ["--crosshair",str(i),"--trace-hud-layout"]) for i in range(6)},
    "ammo": (4, 95, [54], ["--press", "+20:weapon_wheel:60", "--trace-hud-layout"]),
    "fired": (4, 208, [18, 123, 184], ["--press", "+18:r1:6", "--press", "+146:weapon_wheel:55", "--trace-hud-layout"]),
    "steps": (4, 440, [k for first in (274, 302, 345) for k in range(first, first+16)],
              WALK + ["--trace-hud-layout"]),
    "motion": (4, 440, [237, 350], WALK + ["--trace-hud-layout"]),
    "pan": (4, 116, [15,25,39,51,74,90,110], AIM + ["--trace-hud-layout"]),
    "rails": (0, 250, SEAMS, TURN + TORCH),
    "depth": (0, 250, SEAMS, TURN + TORCH + ["--no-flashlight-shadows"]),
    "railoff": (0, 390, [k+140 for k in SEAMS], ["--press", "+18:flashlight:5", "--mouse", "+156:265:12:0"]),
    "walk": (4, 440, [12, 72, 132, 192, 252, 312, 372, 431], WALK),
    "aim": (4, 116, [15, 25, 39, 51, 74, 90, 110], AIM),
    "ring": (4, 90, [54], ["--press", "+20:weapon_wheel:60"]),
    **{f"room{i}": (i, 42, [27], []) for i in range(5)},
    **{f"lamp{i}": (i, 42, [27], TORCH) for i in range(5)}
}

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "states", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("cases", nargs="+", choices=CASES)
    parser.add_argument("--scale", type=int, default=5)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--driver", default="vulkan")
    args = parser.parse_args()
    args.out.mkdir()
    for key in ("exe", "cue", "states"):
        setattr(args, key, getattr(args, key).resolve(strict=True))
    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        list(pool.map(lambda name: capture(args, (name, *CASES[name])), args.cases))

if __name__ == "__main__":
    main()
