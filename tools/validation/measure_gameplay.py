"""Measure host time between guest refresh markers in one uncapped run."""
import argparse
from pathlib import Path
import subprocess
from threading import Timer
from time import perf_counter


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("exe", type=Path)
    parser.add_argument("cue", type=Path)
    parser.add_argument("work", type=Path)
    args = parser.parse_args()
    args.work.mkdir(parents=True, exist_ok=False)
    cmd = [args.exe.resolve(strict=True), "--disc", args.cue.resolve(strict=True),
           "--save-dir", ".", "--headless", "--renderer", "hw", "--gpu-driver", "vulkan",
           "--profile", "legacy", "--skip-intro", "--trace-av", "--trace-game", "--frames", "3050",
           "--press", "865:cross:8", "--press", "2690:r1:24", "--stick", "2810:120:128:0:128:128",
           "--press", "2989:up:120"]
    stamps = {}
    with (args.work / "run.log").open("xb") as log, subprocess.Popen(
            cmd, cwd=args.work, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as proc:
        timer = Timer(180, proc.kill)
        timer.start()
        try:
            for line in proc.stdout:
                if line.startswith(b"[I av "):
                    now = perf_counter()
                    f, flips, *_ = map(int, line.split(b"] ")[1].split())
                    if 2600 <= f <= 3000 and f % 100 == 0:
                        stamps[f] = (now, flips)
                log.write(line)
            if proc.wait() or len(stamps) != 5:
                raise RuntimeError("Missing refresh anchors")
        finally:
            timer.cancel()
            if proc.poll() is None:
                proc.kill()
    with (args.work / "throughput.csv").open("x", encoding="ascii") as out:
        print("start,end,flips,wall_s,uncapped_fps", file=out)
        for start, end in [(i, i+100) for i in range(2600, 3000, 100)] + [(2600, 3000)]:
            seconds = stamps[end][0]-stamps[start][0]
            flips = stamps[end][1]-stamps[start][1]
            row = f"{start},{end},{flips},{seconds:.6f},{flips/seconds:.2f}"
            print(row)
            print(row, file=out)
            if flips != end-start:
                raise RuntimeError("Scene or game cadence changed")


if __name__ == "__main__":
    main()
