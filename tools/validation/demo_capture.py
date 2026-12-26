"""Capture the first USA attract loop. Work dir must be new and private."""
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
    cmd = [exe, "--disc", cue, "--headless", "--save-dir", ".", "--renderer", "hw",
           "--trace-av", "--trace-cd", "--show-fps",
           "--frames", "5110", "--record", "3000:2000:1:demo", *args.extra, "--skip-intro"]
    start = time.monotonic()
    with (work / "run.log").open("xb") as log:
        proc = subprocess.Popen(cmd, cwd=work, stdout=log, stderr=subprocess.STDOUT)
        print(work.name, proc.pid, flush=True)
        try:
            proc.wait(timeout=420)
        finally:
            if proc.poll() is None:
                proc.kill()
                proc.wait()
    lines = (work / "run.log").read_text(errors="replace").splitlines()
    if proc.returncode or not any("frame limit 5110" in line for line in lines):
        raise SystemExit("\n".join(lines[-12:]))
    print(work.name, round(time.monotonic()-start, 2), "s")
    for line in lines[-8:]:
        if line.startswith("[I render"):
            print(line)


if __name__ == "__main__":
    main()
