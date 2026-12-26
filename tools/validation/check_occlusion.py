"""Replay the same L03S02 views as duck_encounters.py, including the lift switch."""
import argparse
from pathlib import Path
import subprocess

from check_motion import records, require


POSES = [(89, 3072), (89, 3300), (89, 2790), (60, 3400), (50, 3072), (50, 2750),
         (90, 3072), (110, 1024), (110, 1380), (110, 600), (140, 100), (140, 1900)]


def place(i):
    dist, yaw = POSES[i]
    return [(0x10d508, 1121506+(dist << 12), 4), (0x10d50c, 528 << 12, 4),
            (0x10d510, 14764109, 4), (0x10d516, yaw, 2), (0x10d61e, 19, 2)]


def run(exe, cue, work, mode):
    work.mkdir()
    cmd = [exe, "--disc", cue, "--headless", "--save-dir", ".", "--profile", "legacy", "--skip-intro",
           "--trace-actors", "--trace-pgxp", "--show-fps", "--renderer", "hw", "--gpu-driver", "vulkan",
           "--scale", "4", "--aspect", "4:3", "--pgxp-cpu", "--pgxp-cull", "--texture-filter", "nearest",
           "--dither", "--frames", "3070", "--press", "865:cross:8", "--poke", "874:a4612:203:2",
           "--poke", "874:96bbe:203:2", "--press", "1920:cross:6"]
    for i in range(len(POSES)):
        # After the first view only X and yaw change. Keep under 32 pokes.
        xyz = place(i)
        for a, v, size in (xyz if i == 0 else (xyz[0], xyz[3])):
            cmd += ["--poke", f"{2110+i*70}:{a:x}:{v:x}:{size}"]
        cmd += ["--shot", f"{2150+i*70}:{i}.png"]
    if mode == "off":
        cmd.append("--no-pgxp-depth")
    if mode == "extended":
        cmd.append("--pgxp-depth")
    with (work/"run.log").open("xb") as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, timeout=360, check=True)
    lines = (work/"run.log").read_text(errors="replace").splitlines()
    game = records(lines, "game")
    depth = {x[0]: x[3] for x in records(lines, "world")}
    for i in range(len(POSES)):
        frame = 2150+i*70
        require(game[frame-1][11] == place(i)[0][1] and game[frame-1][13] == place(i)[2][1],
                f"{mode} view {i} missed position")
        require((work/f"{i}.png").is_file() and (depth[frame] > 0) == (mode != "off"),
                f"{mode} view {i} missing image or incorrect depth state")
    return game


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "out"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    args.out.mkdir()
    runs = [run(args.exe.resolve(), args.cue.resolve(), args.out/m, m) for m in ("world", "off", "extended")]
    require(runs[0] == runs[1] == runs[2], "Depth selection changed simulation")
    print("All 12 angles captured in three modes. Compare local PNGs to the DuckStation walls route.")
