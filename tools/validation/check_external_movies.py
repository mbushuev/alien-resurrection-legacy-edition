"""Exercise external FMV with generated solid colour and constant PCM.
Compile test_movie.c with SDL3 and the runtime headers. No game files needed.
"""
import argparse
import os
import subprocess
from pathlib import Path


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("test", "ffmpeg", "out"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--driver", default="vulkan")
    args = parser.parse_args()
    tool = args.ffmpeg.resolve(strict=True)
    test = args.test.resolve(strict=True)
    args.out.mkdir()
    for name, dims, count, audio in (
        ("short.mkv", "2560x1280", 24, "pcm_s16le"),
        ("silent.mp4", "384x216", 24, None),
        ("aac.mp4", "384x216", 24, "aac"),
        ("uhd.mkv", "3840x2160", 3, None),
        ("oversize.mkv", "3842x2160", 3, None),
    ):
        cmd = [tool, "-nostdin", "-v", "error", "-f", "lavfi", "-i",
               f"color=navy:s={dims}:r=60:d={count/60}"]
        if audio:
            cmd += ["-f", "lavfi", "-i", "aevalsrc=0.1|0.1:s=48000:d=0.36", "-c:a", audio]
        cmd += ["-c:v", "libx264", "-threads", "2", "-preset", "ultrafast", name]
        subprocess.run(cmd, check=True, cwd=args.out, timeout=60)
    env = dict(os.environ, REBORN_FFMPEG=str(tool))
    subprocess.run([test, args.driver], env=env, cwd=args.out, check=True, timeout=90)


if __name__ == "__main__":
    main()
