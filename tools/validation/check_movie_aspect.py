"""Private US disc check for one-field FMV aspect changes on FPS updates."""
import argparse
from pathlib import Path
import re
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "cue", "output"):
        parser.add_argument(name, type=Path)
    opt = parser.parse_args()
    exe, cue = opt.exe.resolve(strict=True), opt.cue.resolve(strict=True)
    opt.output.mkdir()
    shots = [n+d for n in (720, 900, 1440, 1680, 1920, 2040, 2160) for d in (-1, 0, 1)]
    reference = {}
    for enabled in (False, True):
        dest = opt.output / ("on" if enabled else "off")
        dest.mkdir()
        args = [exe, "--disc", cue, "--no-launcher", "--save-dir", ".", "--renderer", "hw",
                "--gpu-driver", "vulkan", "--headless", "--profile", "reborn", "--scale", "1",
                "--frames", "2250", "--trace-av"]
        if enabled:
            args.append("--show-fps")
        for frame in shots:
            args.extend(["--shot", f"{frame}:{frame}.png"])
        log = dest / "run.log"
        with log.open("wb") as stream:
            subprocess.run(args, cwd=dest, stdout=stream, stderr=subprocess.STDOUT,
                           check=True, timeout=180)
        text = log.read_text(errors="replace")
        starts = re.findall(r"\[I movie\] (\d+) sector", text)
        if starts != ["0", "1", "2"] or ("[I fps" in text) != enabled:
            raise RuntimeError(f"Unexpected clip sequence or FPS setting in {dest}: {starts}")
        for frame in shots:
            pixels = (dest / f"{frame}.png").read_bytes()
            if enabled and reference[frame] != pixels:
                raise RuntimeError(f"FPS counter changed the display at field {frame}")
            reference[frame] = pixels
    if len(set(reference.values())) < 3:
        raise RuntimeError("No visible scene changes")
    print(f"{len(shots)} identical captures on/off, three clip starts per run")


if __name__ == "__main__":
    main()
