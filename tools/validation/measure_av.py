"""Measure relative presentation times on local, private captures.
All media stays in the test directory. Only numeric summaries are exported.
"""
from pathlib import Path
import argparse
import csv
import wave
import cv2
import numpy as np
from scipy.signal import correlate

HZ = 33868800 / 566107
RATE = 44100


def compress(image):
    return cv2.resize(image, (40, 30), interpolation=cv2.INTER_AREA).reshape(-1)


def arle(folder):
    frames, pts = [], []
    for path in sorted((folder / "png").glob("frame_*.png"),
                       key=lambda p: int(p.stem.split("_")[-1])):
        frames.append(compress(cv2.imread(str(path), cv2.IMREAD_GRAYSCALE)))
        pts.append((int(path.stem.split("_")[-1]) + 1) * 2 / HZ)
    if len(pts) < 128 * HZ / 2 or np.any(np.diff(pts) > 2.1 / HZ):
        raise ValueError("Expected a complete film recording starting at refresh 2")
    with wave.open(str(folder / "mix.wav"), "rb") as wav:
        if (wav.getframerate(), wav.getnchannels(), wav.getsampwidth()) != (RATE, 2, 2):
            raise ValueError("Expected 44.1 kHz stereo S16")
        samples = np.frombuffer(wav.readframes(wav.getnframes()), dtype="<i2")
        audio = samples.reshape(-1, 2).mean(axis=1, dtype=np.float32) / 32768
    return np.array(pts), np.array(frames), audio


def reference(movie):
    import av

    frames, pts, chunks = [], [], []
    with av.open(str(movie)) as data:
        data.streams.video[0].thread_type = "AUTO"
        for frame in data.decode(video=0, audio=0):
            if isinstance(frame, av.AudioFrame):
                if frame.sample_rate != RATE or frame.format.name != "fltp":
                    raise ValueError("Expected 44.1 kHz planar float audio")
                chunks.append((round(frame.time * RATE), frame.to_ndarray().mean(axis=0)))
            else:
                plane = frame.planes[0]
                y = np.frombuffer(plane, np.uint8, plane.line_size * frame.height)
                frames.append(compress(y.reshape(frame.height, -1)[:, :frame.width]))
                pts.append(frame.time)
    if not chunks or not frames:
        raise ValueError("Missing video or audio")
    audio = np.zeros(chunks[-1][0] + len(chunks[-1][1]), np.float32)
    for i, block in chunks:
        if i + len(block) > 0:
            audio[max(0, i):i+len(block)] = block[max(0, -i):]
    return np.array(pts), np.array(frames), audio


def audio_match(a, b, t, offset, radius, length=1.5):
    """Normalized correlation of a mono mix with DC removed from the query."""
    start = round((t - length / 2) * RATE)
    n = round(length * RATE)
    clip = a[start:start+n].astype(np.float64)
    low = max(0, start + round((offset-radius)*RATE))
    ref = b[low:start+n+round((offset+radius)*RATE)].astype(np.float64)
    if len(clip) != n or len(ref) < n:
        return np.nan, 0.
    clip = clip - np.mean(clip)
    power = np.dot(clip, clip)
    if power < 1e-8:
        return np.nan, 0.
    cs = np.cumsum(np.r_[0., ref*ref], dtype=np.float64)
    denom = np.sqrt(np.maximum(1e-15, (cs[n:] - cs[:-n]) * power))
    cc = correlate(ref, clip, mode="valid", method="fft") / denom
    cc[denom < power * .02] = 0
    k = int(cc.argmax())
    return (low + k - start) / RATE, float(cc[k])


def visual_match(a, b, t, offset, radius, length=1.5):
    """Match a window of luma thumbnails, allowing contrast differences."""
    times, frames = a[:2]
    tb, fb = b[:2]
    idx = np.flatnonzero(abs(times-t) < length/2)
    if not len(idx):
        return np.nan, 0., 0.
    center = np.searchsorted(tb, times[idx[0]] + offset)
    span = round(radius * 60)
    start, stop = max(0, center - span), min(len(tb)-1, center + span)
    if start >= stop:
        return np.nan, 0., 0.
    # Subtract each run's local mean image to remove static HUD and borders.
    clip = frames[idx].astype(np.float32)
    clip -= clip.mean(axis=0)
    movement = np.sqrt(np.mean(clip**2))
    if movement < .35:
        return np.nan, 0., float(movement)
    offsets = tb[start:stop] - times[idx[0]]
    indices = np.searchsorted(tb, times[idx][None, :] + offsets[:, None] - .008)
    valid = np.all(indices < len(tb), axis=1)
    if not valid.any():
        return np.nan, 0., float(movement)
    match = fb[indices[valid]].astype(np.float32)
    match -= match.mean(axis=1, keepdims=True)
    norm = np.sqrt(np.einsum("ijk,ijk->i", match, match) * np.sum(clip*clip))
    score = np.einsum("ijk,jk->i", match, clip) / np.maximum(norm, 1.)
    k = score.argmax()
    return offsets[valid][k], float(score[k]), float(movement)


def measure(name, capture, duck, offset):
    samples = [("film", t) for t in range(24, 129, 2)]
    samples += [("menu_level", t) for t in range(150, 193)]
    for section, t in samples:
        radius = .5 if section == "film" else 1.8
        a, ac = audio_match(capture[2], duck[2], t, offset, radius)
        v, vc, motion = visual_match(capture, duck, t, offset, radius)
        ok = ac >= .90 and vc >= .70 and np.isfinite(a + v)
        yield [name, section, t, f"{a:.7f}", f"{ac:.5f}", f"{v:.7f}", f"{vc:.5f}",
               f"{motion:.4f}", f"{(v-a)*1000:.3f}" if ok else "", int(ok)]


def report(path):
    results = {"before": {}, "revised": {}}
    with path.open(newline="") as src:
        for row in csv.DictReader(src):
            if row["section"] == "film" and row["accepted"] == "1":
                results[row["run"]][int(row["time_s"])] = float(row["relative_ms"])
    common = sorted(results["before"].keys() & results["revised"].keys())
    if not common:
        raise ValueError("No matching film windows. Check the capture offset.")
    for name, run in results.items():
        delta = np.array([run[t] for t in common])
        median, p95 = np.percentile(abs(delta), [50, 95])
        print(f"{name} ({len(common)} paired windows): absolute median {median:.1f} ms, "
              f"p95 {p95:.1f} ms, signed range {delta.min():.1f} to {delta.max():.1f} ms")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path, help="numeric output, or existing CSV to summarize")
    parser.add_argument("--capture", nargs=3, type=Path, metavar=("MOVIE", "BEFORE", "REVISED"),
                        help="DuckStation MP4 and two Reborn capture directories")
    parser.add_argument("--offset", type=float, default=1.8,
                        help="approximate DuckStation PTS minus Reborn time in seconds")
    args = parser.parse_args()
    if args.capture:
        movie, before, revised = args.capture
        duck = reference(movie)
        with args.csv.open("x", newline="") as out:
            writer = csv.writer(out, lineterminator="\n")
            writer.writerow(["run", "section", "time_s", "audio_s", "audio_r", "video_s", "video_r",
                             "motion", "relative_ms", "accepted"])
            for name, folder in (("before", before), ("revised", revised)):
                writer.writerows(measure(name, arle(folder), duck, args.offset))
    report(args.csv)


if __name__ == "__main__":
    main()
