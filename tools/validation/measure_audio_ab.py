"""Private A/B of identical US game states in three audio modes.

Run with a reference EXE, a candidate EXE, the USA CUE and a fresh output path.
Both installations should have matching presentation assets.
"""
import argparse
import csv
import json
import hashlib
import math
from pathlib import Path
import wave

import numpy as np
from check_spatial_audio import capture

SCENES = {"101": (302, 2602), "807": (650, 2850), "907": (650, 2850)}


def rows(folder, key):
    tag = f"[I {key:5}] "
    with (folder/"run.log").open(encoding="utf-8", errors="replace") as stream:
        return [s[len(tag):].split() for s in stream if s.startswith(tag)]


def measure(folder, end, clip, start=2300, last=3010):
    av = rows(folder, "av")
    clock = {int(r[0]): int(r[2]) for r in av}
    audio = folder/"audio.wav"
    with wave.open(str(audio)) as w:
        if w.getparams()[:4] != (2, 2, 44100, clock[last]) or any(int(r[4]) for r in av):
            raise ValueError(f"{folder} audio clock, format or dropped samples")
        data = np.frombuffer(w.readframes(w.getnframes()), dtype="<i2").reshape(-1, 2)
    if clip:
        with wave.open(str(clip), "wb") as w:
            w.setparams((2, 2, 44100, 0, "NONE", "not compressed"))
            w.writeframes(data[clock[start-1]:clock[end-1]].tobytes())
    pcm = data[clock[start-1]:clock[end-1]].astype(float)
    # Summed energy in both channels, 4096-sample Hann windows, 50% overlap.
    n = 4096
    windows = np.lib.stride_tricks.sliding_window_view(pcm, n, axis=0)[::n//2]
    spectrum = np.fft.rfft(windows*np.hanning(n), axis=2)
    spec = (abs(spectrum)**2).mean((0, 1))
    hz = np.fft.rfftfreq(n, 1/44100)

    def band(lo, hi):
        return 10*math.log10(spec[(hz >= lo) & (hz < hi)].sum()/spec.sum())

    def side_mid(lo, hi):
        # Integrate stereo difference/sum power over the whole scene.
        # Full mix here, including binaural direction cues in mode 2.
        keep = (hz >= lo) & (hz < hi)
        left, right = spectrum[:, 0, keep], spectrum[:, 1, keep]
        side = (abs(left - right)**2).sum()
        mid = (abs(left + right)**2).sum()
        if not (side > 0 and mid > 0):
            raise ValueError(f"{folder} degenerate stereo spectrum")
        return round(10*math.log10(side/mid), 3)

    # Pre-master mix, 100 ms RMS measurements. Do not equate late energy
    # with total room return, as the first and late fields can correlate.
    levels = np.array([list(map(float, r[-4:])) for r in rows(folder, "space")
                       if start <= int(r[0]) < end])
    dry, early, late, wet = (levels*levels).sum(0)
    metrics = [10*math.log10(wet/dry), 10*math.log10(late/dry),
               20*math.log10(np.sqrt(np.mean(pcm**2))/32768),
               band(25, 250), band(4000, 16000), np.corrcoef(pcm.T)[0, 1]]
    return [*(round(x, 3) for x in metrics), int(abs(data.astype(int)).max()),
            len(pcm), side_mid(2000, 6000), side_mid(6000, 16000),
            hashlib.sha256(audio.read_bytes()).hexdigest()]


def compare(before, after, out):
    out.mkdir()
    metrics = {}
    with (out/"audio.csv").open("x", newline="") as stream:
        writer = csv.writer(stream)
        writer.writerow(["scene", "version", "mode", "wet_dry_db", "late_dry_db", "rms_dbfs",
                         "low_share_db", "high_share_db", "lr_corr", "peak", "frames",
                         "side_mid_2_6_khz_db", "side_mid_6_16_khz_db", "wav_sha256"])
        for scene, (_, end) in SCENES.items():
            classic = None
            for mode in range(3):
                old, new = (p/f"{scene}-{mode}" for p in (before, after))
                for tag in ("game", "arms", "eye", "actor", "av"):
                    a = rows(old, tag)
                    if a != rows(new, tag) or (tag in ("game", "av") and not a):
                        raise ValueError(f"{scene} mode {mode} changed {tag}")
                for label, folder in (("old", old), ("new", new)):
                    name = f"{scene}-{label}-{mode}.wav"
                    line = measure(folder, end, out/name if mode or label == "old" else None)
                    writer.writerow([scene, label, mode, *line])
                    if mode or label == "old":
                        metrics[Path(name).stem] = [line[0], line[2], *line[8:10]]
                    if not mode:
                        if classic and line[-1] != classic:
                            raise ValueError(f"{scene} Classic WAV changed")
                        classic = line[-1]
                    elif line[6] >= 32767:
                        raise ValueError(f"{name} clipping")
                    print(scene, label, mode, *line[:5], "side/mid", *line[8:10])
                    if label == "new":
                        if mode == 0:
                            reference = line[8:10]
                        elif any(x < ref - 0.5 for x, ref in zip(line[8:10], reference)):
                            raise ValueError(f"{name} lost stereo width vs Classic {reference}")
    template = Path(__file__).with_name("audio_compare.html").read_text(encoding="utf-8")
    (out/"compare.html").write_text(
        template.replace("__MEASUREMENTS__", json.dumps(metrics)), encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("before", "after", "cue", "out"):
        parser.add_argument(name, type=Path)
    opt = parser.parse_args()
    opt.out.mkdir()
    cue = opt.cue.resolve(strict=True)
    old, new = opt.before.resolve(strict=True), opt.after.resolve(strict=True)
    for name in ("old", "new"):
        (opt.out/name).mkdir()
    for scene, (steps, _) in SCENES.items():
        capture(old, cue, opt.out/scene, "--audio-mode 2 --frames 2220 --press 865:cross:8 "
                f"--poke 874:a4612:{scene}:2 --poke 874:96bbe:{scene}:2 "
                "--press 1920:cross:6 --save-state 2200:entry.state")
        for version, exe in (("old", old), ("new", new)):
            for mode in range(3):
                capture(exe, cue, opt.out/version/f"{scene}-{mode}",
                        f"--audio-mode {mode} --trace-av --trace-actors --trace-spatial "
                        f"--wav audio.wav --frames 3010 --load-state 800:../../{scene}/entry.state "
                        f"--stick 2300:{steps}:128:0:128:128 " +
                        ("--press 2530:r1:40" if scene == "807" else ""))
    compare(opt.out/"old", opt.out/"new", opt.out/"evidence")


if __name__ == "__main__":
    main()
