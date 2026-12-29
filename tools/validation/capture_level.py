"""Capture the start of level one on a fresh Reborn profile. Requires the USA disc."""
import argparse
from pathlib import Path
import subprocess

HZ = 33868800 / 566107


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("cue", type=Path)
    parser.add_argument("dest", type=Path, help="new directory for log, PNG frames and WAV")
    parser.add_argument("--play-frame", type=int, default=8900, help="first CD Play in --trace-cd")
    parser.add_argument("--legacy", action="store_true", help="omit --trace-av on older builds")
    parser.add_argument("--cross-delay", type=int, default=0, help="extra refreshes before Cross")
    parser.add_argument("--late-only", action="store_true", help="only capture PNGs from refresh 10600")
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    cue = args.cue.resolve(strict=True)
    work = args.dest.resolve()
    work.mkdir(parents=True, exist_ok=False)
    (work / "png").mkdir()

    def frame(seconds):
        return args.play_frame + round(seconds * HZ)

    end = frame(45)
    first = 10600 if args.late_only else 2
    cmd = [exe, "--headless", "--disc", cue, "--save-dir", ".", "--trace-cd", "--show-fps",
           "--wav", "mix.wav", "--frames", str(end), "--press", f"{frame(4)+args.cross_delay}:cross:8",
           "--press", f"{frame(34.5)}:r1:24", "--stick", f"{frame(36.5)}:120:128:0:128:128",
           "--press", f"{frame(39.5)}:up:120", "--record", f"{first}:{1+(end-first)//2}:2:png/frame"]
    if not args.legacy:
        cmd.append("--trace-av")
    with (work / "out.log").open("xb") as log:
        subprocess.run(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT, timeout=360, check=True)
    lines = (work / "out.log").read_text(errors="replace").splitlines()
    play = next(int(line.split()[2]) for line in lines if line.startswith("[I drive]") and
                line.split()[3] == "03")
    if play != args.play_frame:
        raise RuntimeError(f"Menu Play at {play}. Repeat in a new directory with --play-frame {play}.")
    if not any(f"reached frame limit {end}" in line for line in lines):
        raise RuntimeError("Incomplete run. See out.log.")


if __name__ == "__main__":
    main()
