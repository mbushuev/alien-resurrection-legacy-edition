"""Motion estimates for restoring the intro. Store no additional video frames."""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import subprocess
import threading
import time

import cv2
import numpy as np

from fmv_intro_predict import check, D, H, N, W


LOCAL = threading.local()


def flow(a, b):
    # Fit motion at 2x MDEC resolution and keep the field at the finest
    # patch scale. The opposite direction is estimated independently.
    if not hasattr(LOCAL, "dis"):
        dis = cv2.DISOpticalFlow_create(cv2.DISOPTICAL_FLOW_PRESET_FAST)
        dis.setFinestScale(1)
        LOCAL.dis = dis
    v = LOCAL.dis.calc(a, b, None)
    v = cv2.resize(v, (W//4, H//4), interpolation=cv2.INTER_AREA)
    return (v*64).round().clip(-32767, 32767).astype(np.int16)


def pair(adjacent):
    a, b = adjacent
    error = cv2.absdiff(a, b)
    if cv2.mean(error)[0] > 28 or np.mean(error > 42) > .24:
        # Keep a sentinel outside the range of valid motion.
        return np.full((2, H//4, W//4, 2), -32768, np.int16)
    return np.stack((flow(a, b), flow(b, a)))


def estimate(exe, path, output, *, expected=D):
    check(path, expected)
    cv2.setNumThreads(1)
    start = time.perf_counter()
    cmd = [exe, "-hide_banner", "-nostdin", "-v", "error", "-xerror", "-threads", "3",
           "-i", path, "-an", "-vf", f"trim=start_frame=8:end_frame={N+8},scale=640:320:flags=area",
           "-fps_mode", "passthrough", "-pix_fmt", "gray", "-f", "rawvideo", "-"]
    with output.open("xb") as file, ThreadPoolExecutor(max_workers=5) as pool:
        with subprocess.Popen(cmd, stdout=subprocess.PIPE) as p:
            try:
                def read():
                    return np.frombuffer(p.stdout.read(H*W//4), np.uint8).reshape(H//2, W//2)
                tail = read()
                for i in range(0, N-1, 60):
                    images = [tail]+[read() for _ in range(min(60, N-1-i))]
                    for v in pool.map(pair, zip(images, images[1:])):
                        v.tofile(file)
                    tail = images[-1]
                    if i % 600 == 0:
                        print(i, round(time.perf_counter()-start, 2), flush=True)
                if p.stdout.read(1) or p.wait():
                    raise RuntimeError("Bad decoded baseline")
            finally:
                if p.poll() is None:
                    p.terminate()
    if output.stat().st_size != (N-1)*H*W//2:
        raise ValueError("Incomplete motion field")
    print("seconds", round(time.perf_counter()-start, 2))


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("baseline", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    args = parser.parse_args()
    estimate(args.ffmpeg, args.baseline, args.output)
