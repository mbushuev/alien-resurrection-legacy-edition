"""Run a repeatable, isolated USA hardware route. Image output stays local."""
import argparse
from pathlib import Path
import subprocess
import time


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("cue", type=Path)
    parser.add_argument("work", type=Path)
    parser.add_argument("extra", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    exe = args.exe.resolve(strict=True)
    cue = args.cue.resolve(strict=True)
    work = args.work.resolve()
    work.mkdir(parents=True, exist_ok=False)
    cmd = [exe, "--headless", "--renderer", "hw", "--disc", cue, "--save-dir", ".",
           "--skip-intro", "--press", "865:cross:8", "--press", "2690:r1:24",
           "--stick", "2810:120:128:0:128:128", "--press", "2989:up:120",
           "--show-fps", "--trace-pgxp", "--trace-cd", "--frames", "3230",
           "--scale", "4", "--pgxp", *args.extra]
    for f in [815, 2622, 2698, 2808, 2840, 2868, 2896, 2925, 2960, 3002, 3050, 3220]:
        cmd += ["--shot", f"{f}:{f}.png"]
    start = time.monotonic()
    with (work / "out.log").open("xb") as log:
        proc = subprocess.Popen(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT)
        print(work.name, proc.pid, flush=True)
        try:
            proc.wait(timeout=240)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    lines = (work / "out.log").read_text(errors="replace").splitlines()
    if proc.returncode or not any("frame limit 3230" in x for x in lines):
        raise SystemExit("\n".join(lines[-10:]))
    rows = [list(map(int, x.split("] ")[1].split())) for x in lines if x.startswith("[I pgxp")]
    if len(rows) != 3230 or not (work / "3220.png").is_file():
        raise SystemExit("Missing hardware diagnostics or capture")
    print(work.name, round(time.monotonic()-start, 2), "s, frames 2600..3020",
          [sum(col) for col in list(zip(*rows[2599:3020]))[1:]])


if __name__ == "__main__":
    main()
