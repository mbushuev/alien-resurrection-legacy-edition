"""Run New Game on SLUS-00633 with and without the intro, in fresh profiles."""
import argparse
from pathlib import Path
import subprocess

from PIL import Image


def check_pixels(folder):
    # The fallback PS1 panel can still draw even when the HD overlay is off.
    # Count saturated green in the top-left panel at our fixed 16:9 points.
    counts = []
    for frame in ("menu", "scene", "play"):
        with Image.open(folder / (frame + ".png")) as im:
            assert im.size == (853, 480), im.size
            px = im.convert("RGB").load()
            count = 0
            for y in range(10, 60):
                for x in range(14, 175):
                    r, g, b = px[x, y]
                    count += g > r + 15 and g > b + 12
            counts.append(count)
    print("Green pixels (menu, scene, play):", counts)
    assert max(counts[:2]) < 20 and counts[2] > 45, counts


def check(args, name, first, second, end, lower_bound):
    folder = args.out / name
    folder.mkdir()
    cmd = [args.exe, "--disc", args.cue, "--save-dir", ".", "--profile", "modern",
           "--loc", "ru", "--headless", "--scale", "2", "--renderer", "hw",
           "--gpu-driver", args.driver, "--trace-controls", "--frames", str(end),
           "--press", f"{first}:cross:8", "--press", f"{second}:cross:6"]
    if name == "skip":
        cmd += ["--skip-intro", "--shot", "878:menu.png", "--shot", "1537:scene.png",
                "--shot", "2670:play.png"]
    with (folder / "run.log").open("xb") as log:
        subprocess.run(cmd, cwd=folder, stdout=log, stderr=subprocess.STDOUT,
                       timeout=240, check=True)
    report = (folder / "run.log").read_text(encoding="utf-8", errors="replace")
    assert "GPU device: " + args.driver in report
    rows = [tuple(map(int, line.split("] ", 1)[1].split()))
            for line in report.splitlines() if line.startswith("[I hud")]
    assert [r[0] for r in rows] == list(range(1, end + 1)), "incomplete trace"
    if name == "skip":
        check_pixels(folder)
    if name == "full":
        assert any(r[8] for r in rows), "no RGB24 movie"
    # Check actual eligibility, even while the native HUD may be hidden.
    live = [r[0] for r in rows if r[-1]]
    assert live and lower_bound <= live[0] <= end - 159, (name, live[:5])
    assert live == list(range(live[0], end + 1)), "HUD dropped during gameplay"
    assert all(r[2] == 1 and not r[5] and not r[6] and r[7] and not r[8] and r[12]
               for r in rows if r[-1]), "HUD during non-playable display"
    print(f"{name}: first HUD {live[0]}, {len(live)} consecutive ticks through {end}")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", choices=("vulkan", "direct3d12"), default="vulkan")
    args = parser.parse_args()
    args.exe = args.exe.resolve(strict=True)
    args.cue = args.cue.resolve(strict=True)
    args.out.mkdir()
    check(args, "skip", 865, 1920, 2750, 2500)
    check(args, "full", 9180, 10300, 11550, 10800)


if __name__ == "__main__":
    main()
