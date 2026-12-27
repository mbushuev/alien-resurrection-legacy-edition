"""Exercise scale, MSAA and filter changes while paused in the US slot 4 corridor."""
import argparse
import re
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("exe", "cue", "state", "out"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--driver", default="vulkan")
    args = parser.parse_args()
    state = args.state.resolve(strict=True)
    data = state.read_bytes()
    marker = data.rfind(b"HOST")
    if marker < 0 or int.from_bytes(data[marker+4:marker+12], "little") != 83553:
        raise ValueError("This test needs the stationary slot 4 corridor at frame 83553")
    actions = ("SCALE", "MSAA", "SCALE", "MSAA", "VIDEO", "VIDEO")
    keys = ",WAIT22,".join(f"F2,WAIT4,{token},WAIT4,Escape" for token in actions)
    cmd = [args.exe.resolve(strict=True), "--disc", args.cue.resolve(strict=True),
           "--save-dir", ".", "--renderer", "hw", "--gpu-driver", args.driver,
           "--window-test", "--profile", "reborn", "--skip-intro", "--scale", "3",
           "--msaa", "4", "--texture-cache", "--texture-filter", "mmpx4",
           "--mipmaps", "--anisotropy", "16", "--pgxp-cpu", "--pgxp-cull",
           "--true-color", "--pgxp-depth", "--trace-perf", "--trace-av",
           "--frames", "83770", "--load-state", f"800:{state}", "--overlay-keys", "83585:"+keys]
    args.out.mkdir()
    with (args.out/"run.log").open("xb") as log:
        subprocess.run(cmd, check=True, stdout=log, stderr=subprocess.STDOUT, cwd=args.out, timeout=160)
    text = (args.out/"run.log").read_text(encoding="utf-8", errors="replace")
    check(text)


def check(text):
    transitions = re.findall(r"live (\d+)x MSAA (\d+)x filter (\d+)", text)
    expected = [("2","4","3"), ("2","1","3"), ("3","1","3"), ("3","4","3"),
                ("1","1","0"), ("3","4","2")]
    if transitions != expected or "reached frame limit 83770" not in text:
        raise ValueError(f"Unexpected transitions {transitions}")
    for i, block in enumerate(text.split("[I overlay] opened at frame ")[1:]):
        if i >= len(expected):
            raise ValueError("Unexpected additional pause")
        frame = int(block.splitlines()[0])
        entries = [list(map(int, row[10:].split())) for row in block.splitlines()
                   if row.startswith("[I perf ")]
        uploads = sum(r[6] for r in entries[:5])
        sizes = [r[8] for r in entries[:5]]
        print(frame, *transitions[i], "uploads", uploads, "KiB", sizes)
        if len(sizes) < 5:
            raise ValueError("Missing frame stats")
        if i == 0:
            baseline = sizes[0]
        if i < 4 and (uploads or not baseline or any(s != baseline for s in sizes)):
            raise ValueError("Unexpected MMPX rebuild")
        if i == 4 and sizes[-1] != 0:
            raise ValueError("Cache survived being disabled")
        if i == 5 and not (0 < uploads < 1000 and sizes[-1] > 0):
            raise ValueError("MMPX2 did not repopulate")
    if text.count("[I overlay] opened at frame ") != len(expected):
        raise ValueError("Missing overlay action")


if __name__ == "__main__":
    main()
