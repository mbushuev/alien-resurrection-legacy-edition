"""Private UI captures using only scripted events in fresh profiles."""
import argparse
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--driver", choices=("vulkan", "direct3d12"), default="vulkan")
    args = parser.parse_args()
    args.out.mkdir()
    cmd = [args.exe.resolve(strict=True), "--disc", args.cue.resolve(strict=True),
           "--save-dir", ".", "--renderer", "hw", "--gpu-driver", args.driver]

    def run(folder, *options):
        dest = args.out / folder
        dest.mkdir(exist_ok=True)
        with (dest / "run.log").open("ab") as log:
            subprocess.run(cmd + list(options), cwd=dest, stdout=log, stderr=subprocess.STDOUT,
                           check=True, timeout=160)

    for name, page, steps in [("overview", "settings", 4), ("fov", "settings", 10),
                              ("graphics", "settings", 24), ("controls", "controls", 8)]:
        run(name, "--profile", "modern", "--scale", "3", "--loc", "ru", "--launcher-page", page,
            "--launcher-keys", ",".join(["Down"] * steps), "--launcher-shot", "page.png")
    run("language", "--profile", "vanilla", "--scale", "3", "--launcher-page", "settings",
        "--launcher-keys", "Down,Down,Right", "--launcher-shot", "switch.png")
    config = args.out / "language/config.ini"
    assert "loc_lang = ru" in config.read_text(encoding="utf-8")
    run("language", "--scale", "3", "--launcher-page", "settings", "--launcher-shot", "reopen.png")
    keys = ("F2,Down,Down,Down,Return,Down,Down,Down,SHOT," + "Down," * 12 +
            "SHOT," + "Down," * 12 + "SHOT," + "Down," * 10 +
            "SHOT,Escape,Down,Return," + "Down," * 12 + "SHOT,Return,SHOT,Escape,Escape,Escape")
    assert len(keys.split(",")) <= 128
    run("pause", "--profile", "modern", "--loc", "ru", "--window-test", "--skip-intro",
        "--overlay-keys", "2670:" + keys, "--frames", "2810", "--press", "865:cross:8",
        "--press", "1920:cross:6")
    assert len(list((args.out / "pause").glob("overlay_*.png"))) == 6
    print("Both launcher pages, Vanilla language change and six F2 captures completed.")


if __name__ == "__main__":
    main()
