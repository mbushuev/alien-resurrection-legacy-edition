"""Find nearby reference views by local frame content. Writes only user-local stills."""
import argparse
from pathlib import Path
import cv2
import numpy as np


def norm(image):
    small = cv2.resize(image, (128, 96), interpolation=cv2.INTER_AREA)
    arr = cv2.cvtColor(small, cv2.COLOR_BGR2GRAY).astype(np.float32)
    arr -= arr.mean()
    return arr / max(1, np.linalg.norm(arr))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("movie", type=Path)
    parser.add_argument("route", type=Path)
    parser.add_argument("work", type=Path)
    parser.add_argument("--demo", action="store_true", help="use 75 seconds after menu Play")
    parser.add_argument("--film", action="store_true", help="match opening film at refresh 1800")
    args = parser.parse_args()
    args.work.mkdir(exist_ok=False)
    cap = cv2.VideoCapture(str(args.movie))
    fps = cap.get(cv2.CAP_PROP_FPS)
    play = int(cap.get(cv2.CAP_PROP_FRAME_COUNT) - (75 if args.demo else 45)*fps)
    frames = [815, 2622, 2698, 2808, 2840, 2868, 2896, 2925, 2960, 3002, 3050]
    if args.demo:
        frames = [3300, 3600, 3900, 4200, 4500]
    if args.film:
        frames = [1800]
    for frame in frames:
        query = norm(cv2.imread(str(args.route / f"{frame}.png")))
        center = play + frame - 626
        radius = 45 if args.demo or frame < 2810 else 10
        if args.film:
            # First movie sector around 23 s after capture starts on fast boot.
            center = int(23*fps) + frame - 1225
            radius = 120
        cap.set(cv2.CAP_PROP_POS_FRAMES, center-radius)
        best = -2
        for i in range(center-radius, center+radius+1):
            ok, image = cap.read()
            if ok:
                score = np.sum(query * norm(image))
                if score > best:
                    best, index, match = score, i, image
        if best == -2 or not cv2.imwrite(str(args.work / f"{frame}.png"), match):
            raise RuntimeError(f"No match for {frame}")
        print(frame, index, round(index/fps, 4), round(float(best), 4))
    cap.release()


if __name__ == "__main__":
    main()
