"""Prepare an unenhanced US intro for external restoration, or validate a same-rate render.

Only stock FFmpeg. The external desktop application's trial watermark stays
intact. Never crop, mask, replace or inpaint portions of the rendered video.
"""
import argparse
from fractions import Fraction
import hashlib
from pathlib import Path
import re
import sys

if sys.path[0] == str(Path(__file__).resolve().parent):
    sys.path.append(sys.path.pop(0))

from fmv_intro_predict import check, SOURCE, N, W, H
from prepare_fmv import FIELD_HZ, ff, measure, pcm


RATE = FIELD_HZ/2
HEAD, TAIL = 8, 37
TOTAL = N+HEAD+TAIL
E_SHA = "db01f7b92894395e8e624e72ec4c5f1b342ccd6c77cef251755fe2db2d790686"


def verify(tool, path, width, height, count, tolerance):
    data = ff(tool, "-i", path, "-map", "0:v:0", "-an", "-vf", "showinfo=checksum=0",
              "-fps_mode", "passthrough", "-f", "null", "-").stderr.decode(errors="replace")
    rate = re.search(r"config in time_base: (\d+/\d+)", data)
    times = [int(x) for x in re.findall(r"\bn:\s*\d+ pts:\s*(-?\d+) ", data)]
    if not rate or len(times) != count or data.count(f" s:{width}x{height} ") != count:
        raise ValueError(f"{path} expected {count} frames at {width}x{height}, decoded {len(times)}")
    tick = Fraction(rate[1])
    max_error = max(abs((t-times[0])*tick-i/RATE) for i, t in enumerate(times))
    if max_error > tolerance:
        raise ValueError(f"Unexpected timebase or dropped pictures, max error {float(max_error)*1000} ms")
    print(path.name, width, height, count, "max relative PTS error (ms)", float(max_error)*1000)


def prepare(tool, src, dest):
    check(src, SOURCE)
    # The PSX STR demuxer assumes 15 Hz. Feed the original frames back with
    # their measured in-game clock. Normalize full-range MDEC once for H.264.
    conversion = "scale=iw:ih:in_range=pc:out_range=tv,format=yuv420p"
    plain = ff(tool, "-v", "error", "-i", src, "-map", "0:v:0", "-vf", conversion,
               "-fps_mode", "passthrough", "-f", "rawvideo", "-").stdout
    size = 320*160*3//2
    if len(plain) != size*N:
        raise ValueError("Unexpected MDEC frame count")
    timed = plain[:size]*HEAD + plain + plain[-size:]*TAIL
    import subprocess
    subprocess.run([tool, "-hide_banner", "-nostdin", "-v", "error", "-xerror", "-n",
                    "-f", "rawvideo", "-pix_fmt", "yuv420p", "-s", "320x160",
                    "-framerate", str(RATE), "-i", "pipe:0", "-an", "-vf", "setsar=1",
                    "-c:v", "libx264", "-threads", "4", "-preset", "fast", "-qp", "0",
                    "-color_range", "tv", "-colorspace", "smpte170m", "-fps_mode", "passthrough",
                    "-enc_time_base:v", "filter", "-video_track_timescale", str(RATE.numerator),
                    "-movflags", "+faststart", dest], input=timed, check=True)
    verify(tool, dest, 320, 160, TOTAL, 0)
    decoded = ff(tool, "-v", "error", "-i", dest, "-map", "0:v:0", "-fps_mode", "passthrough",
                 "-pix_fmt", "yuv420p", "-f", "rawvideo", "-").stdout
    if timed != decoded:
        raise ValueError("Handoff not lossless")
    print("Decoded YUV", hashlib.sha256(decoded).hexdigest())


def compare(tool, e, render, out, model):
    check(e, E_SHA)
    verify(tool, render, W, H, TOTAL, Fraction(1, 1000))
    measure(tool, e, W, H, TOTAL, output=True)
    # Remux the complete trial output and the previously validated XA audio.
    target = out/f"Intro-{model}.mkv"
    ff(tool, "-v", "error", "-i", render, "-i", e, "-map", "0:v:0", "-map", "1:a:0",
       "-c", "copy", target)
    verify(tool, target, W, H, TOTAL, Fraction(2, 1000))
    if pcm(tool, target) != pcm(tool, e):
        raise ValueError("PCM changed")
    side_by_side(tool, e, target, out/f"Compare-E-{model}.mp4")


def side_by_side(tool, e, target, pair):
    # Feed the verified equal-length MKVs on one exact clock. A mixed
    # MKV+MP4 stack can otherwise lose the final hold in the MP4 edit list.
    # Both full frames remain visible, original E on the left.
    taps = [f"[{i}:v]settb=expr=1/{RATE.numerator},setpts=N*{RATE.denominator},setsar=1[v{i}]"
            for i in range(2)]
    filters = ";".join(taps)+f";[v0][v1]hstack=inputs=2,settb=expr=1/{RATE.numerator},setpts=N*{RATE.denominator}[out]"
    ff(tool, "-v", "error", "-i", e, "-i", target, "-filter_complex", filters,
       "-map", "[out]", "-an", "-fps_mode", "cfr", "-r:v", str(RATE),
       "-enc_time_base:v", str(1/RATE),
       "-video_track_timescale", str(RATE.numerator), "-c:v", "libx264", "-threads", "6",
       "-preset", "fast", "-crf", "13", "-pix_fmt", "yuv420p", "-movflags", "+faststart", pair)
    verify(tool, pair, W*2, H, TOTAL, 0)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--out", type=Path, required=True)
    task = parser.add_mutually_exclusive_group(required=True)
    task.add_argument("--source", type=Path)
    task.add_argument("--render", type=Path)
    parser.add_argument("--baseline", type=Path)
    parser.add_argument("--model", choices=("Iris", "Rhea"), default="Iris")
    args = parser.parse_args()
    if args.render and not args.baseline:
        parser.error("--render requires --baseline pointing to E")
    args.out.mkdir(exist_ok=True, parents=True)
    if args.source:
        prepare(args.ffmpeg, args.source, args.out/"Intro-Source.mp4")
    else:
        compare(args.ffmpeg, args.baseline, args.render, args.out, args.model)
