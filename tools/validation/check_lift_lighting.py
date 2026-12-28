"""Private NTSC-U, put the player in front of the first elevator switch."""
import argparse
from pathlib import Path
from check_frame_time import launch
from check_panels import templates, name

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("exe", "cue", "track", "out"):
        parser.add_argument(key, type=Path)
    parser.add_argument("--torch", action="store_true")
    parser.add_argument("--driver", default="vulkan")
    parser.add_argument("--side", action="store_true")
    parser.add_argument("--native", action="store_true")
    args = parser.parse_args()
    args.exe, args.cue = args.exe.resolve(), args.cue.resolve()
    args.textures = args.exe.parent / "textures"
    args.state = None
    args.window = False
    args.path_tracing = args.modern = args.full_depth = True
    panel = next(v for v in templates(args.track) if name(v) == "0102-08")
    room, x, y, z = panel[2], *panel[8:]
    opts = ["--trace-actors", "--trace-av", "--trace-lighting", "--frames", "2801",
            "--press", "865:cross:8", "--poke", "874:a4612:201:2", "--poke", "874:96bbe:201:2",
            "--press", "1920:cross:6", "--press", "2190:r2:8", "--press", "2332:r2:6"]
    for addr, value, size in [(0x10d508, x, 4), (0x10d50c, y+(36 << 12), 4),
                              (0x10d510, z+(89 << 12), 4), (0x10d516, 2048, 2), (0x10d61e, room, 2)]:
        opts += ["--poke", f"2110:{addr:x}:{value & 0xffffffff:x}:{size}"]
    if args.native:
        opts += ["--no-room-relight"]
    if args.side:
        opts += ["--mouse", "2220:39:13:-2"]
    for t in (2180, 2210, 2260, 2320, 2380, 2420, 2460, 2500, 2540, 2600, 2680, 2780):
        opts += ["--shot", f"{t}:{t}.png"]
    lines = launch(args, opts)
    rides = [list(map(int, x.split("] ")[1].split())) for x in lines if x.startswith("[I lift ]")]
    assert any(r[3] == 8 and r[8] for r in rides)
    assert rides[-1][3] == 11 and not rides[-1][8]
    print("lift arrived", rides[-1][0], "room", rides[-1][3])

if __name__ == "__main__":
    main()
