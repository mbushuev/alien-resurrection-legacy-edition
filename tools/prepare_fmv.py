"""Create verified 4x FMV for personal use from the seven US STRs.

Pass the directory from extract_movies.py or fmv_raw/raw_str. Requires FFmpeg
with zscale, deblock and libx264, plus hqdn3d and cas for the default profile
or atadenoise and bilateral for --smooth. No game files are installed.
"""
import argparse
from fractions import Fraction
import hashlib
import json
import math
from pathlib import Path
import re
import subprocess

FIELD_HZ = Fraction(33868800, 566107)  # src/runtime/psx.h
# width, height, complete MDEC frames, NTSC fields per frame, stereo XA samples
CLIPS = {
    0: (320, 240, 135, 4, 350784),
    1: (320, 160, 140, 2, 282240),
    2: (320, 160, 3336, 2, 8465184),
    3: (320, 160, 2734, 2, 3479616),
    20: (192, 160, 346, 2, 441504),
    30: (320, 160, 286, 2, 379008),
    40: (320, 160, 631, 2, 832608),
}
# Full ISO extents include one more XA packet than the trimmed masters
# for four clips. Keep it, except for the verified silent intro padding.
FULL_SAMPLES = {0: 352800, 1: 284256, 2: 8467200, 3: 3481632}


def filters(mid, *, smooth=False):
    # Explicitly convert MDEC full-range into the player's TV-range YUV.
    chain = ["scale=iw:ih:in_range=pc:out_range=tv", "format=yuv420p"]
    cinematic = mid not in (0, 1, 20)
    if cinematic and smooth:
        # Filter at MDEC resolution. Restrict temporal averaging to nearby
        # values and keep the spatial filter from crossing high-contrast edges.
        chain += ["deblock=filter=weak:block=8:alpha=0.075:beta=0.04:gamma=0.04:delta=0.04",
                  "atadenoise=s=5:a=s:0a=0.025:0b=0.050:1a=0.032:1b=0.065:2a=0.032:2b=0.065",
                  "bilateral=sigmaS=0.78:sigmaR=0.028:planes=7"]
    elif cinematic:
        chain += ["deblock=filter=weak:block=8:alpha=0.055:beta=0.03:gamma=0.03:delta=0.03",
                  "hqdn3d=0.45:0.65:0.6:0.85"]
    chain.append("zscale=w=iw*4:h=ih*4:filter=spline36")
    if not smooth:
        chain.append("cas=strength=0.30:planes=1")
    chain.append("setsar=1")
    return ",".join(chain)


def ff(tool, *args):
    return subprocess.run([tool, "-nostdin", "-hide_banner", "-nostats", "-xerror", "-n", *args],
                          stdout=subprocess.PIPE, stderr=subprocess.PIPE, check=True)


def pcm(tool, path):
    return ff(tool, "-v", "error", "-i", path, "-map", "0:a:0", "-c:a", "pcm_s16le",
              "-f", "s16le", "-").stdout


def measure(tool, path, width, height, count, output=False):
    log = ff(tool, "-i", path, "-map", "0:v:0", "-vf", "showinfo=checksum=0",
             "-fps_mode", "passthrough", "-f", "null", "-").stderr.decode(errors="replace")
    times = [int(x) for x in re.findall(r"\bn:\s*\d+ pts:\s*(-?\d+) ", log)]
    if ("37800 Hz, stereo" not in log or len(times) != count or
            log.count(f" s:{width}x{height} ") != count or
            (output and "config in time_base: 1/1000," not in log)):
        raise ValueError(f"{path}: unexpected format, frame count ({len(times)}) or size")
    return times


def build(tool, source, out, mid, *, smooth=False):
    w, h, count, fields, samples = CLIPS[mid]
    target = out / "movies" / f"{mid}.mkv"
    measure(tool, source, w, h, count)
    audio = pcm(tool, source)
    if len(audio) not in (4*samples, 4*FULL_SAMPLES.get(mid, samples)):
        raise ValueError(f"{source}: unexpected sample count")
    # 2.STR has over 111 s of trailing zero samples. Never discard audible data.
    if mid == 2:
        # RGB24 stays on during the loading picture. Return to the game
        # just after the audio tail, before that picture would be hidden.
        cut = 113 * 37800 * 4
        if audio[cut:].strip(b"\0"):
            raise ValueError("Unexpected audio in the intro padding")
        audio = audio[:cut]
    # The STR demuxer reports 15 fps even for the 30 fps clips. XA continues
    # after video. Hold the last picture through that interval and the change
    # of scene. The guest still decides when to stop or skip the clip.
    rate = FIELD_HZ / fields
    # The RGB24 display becomes active before the first MDEC flip.
    # Align the picture with the native disc presentation, leaving XA at t=0.
    lead = {0: 2, 1: 2, 2: 8}.get(mid, 0)
    guard = Fraction(1, 8) if mid != 2 else 0
    total = max(count + lead, math.ceil((Fraction(len(audio), 4*37800) + guard)*rate))
    vf = filters(mid, smooth=smooth) + f",tpad=start_mode=clone:start={lead}:stop_mode=clone:stop={total-count-lead}"
    ff(tool, "-loglevel", "error", "-filter_threads", "4", "-r:v", str(rate), "-i", source,
       "-map", "0:v:0", "-map", "0:a:0", "-vf", vf, "-fps_mode", "passthrough",
       "-enc_time_base:v", "filter", "-c:v", "libx264", "-threads", "6", "-preset", "fast",
       "-crf", "13", "-pix_fmt", "yuv420p", "-color_range", "tv", "-c:a", "pcm_s16le",
       "-af", f"atrim=end_sample={len(audio)//4}", "-map_metadata", "-1", target)
    pts = measure(tool, target, 4*w, 4*h, total, output=True)
    delta = max(abs(t - i*1000/rate) for i, t in enumerate(pts))
    if delta > Fraction(1, 2) or pcm(tool, target) != audio:
        raise ValueError(f"Clip {mid} failed validation: check timestamps and PCM")
    print(f"{mid}: {4*w}x{4*h}, {count} + {total-count} held, "
          f"max error {float(delta):.4f} ms, PCM OK", flush=True)
    with target.open("rb") as stream:
        digest = hashlib.sha256()
        for block in iter(lambda: stream.read(1024*1024), b""):
            digest.update(block)
    return dict(id=mid, source_frames=count, lead_frames=lead, end_hold=total-count-lead, rate=str(rate),
                width=4*w, height=4*h, max_pts_error_ms=float(delta), samples=len(audio)//4,
                pcm_sha256=hashlib.sha256(audio).hexdigest(), file_sha256=digest.hexdigest(), filters=vf)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("masters", type=Path, help="directory containing the requested STR files")
    parser.add_argument("output", type=Path, help="new directory outside the game")
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--smooth", action="store_true",
                        help="reduce block edges and temporal noise without sharpening")
    parser.add_argument("--intro-only", action="store_true", help="process only the opening cinematic (2.STR)")
    parser.add_argument("--compare", action="store_true", help="create a silent 4 second intro comparison")
    args = parser.parse_args()
    sources = {}
    for mid in ((2,) if args.intro_only else CLIPS):
        paths = [p for p in args.masters.iterdir() if p.name.lower() == f"{mid}.str"]
        if len(paths) != 1:
            parser.error(f"Expected one {mid}.STR in {args.masters}")
        sources[mid] = paths[0]
    tool = args.ffmpeg
    version = ff(tool, "-version").stdout.decode(errors="replace").splitlines()[0]
    args.output.mkdir()
    (args.output/"movies").mkdir()
    clips = [build(tool, path, args.output, mid, smooth=args.smooth) for mid, path in sources.items()]
    (args.output/"checks.json").write_text(json.dumps(dict(ffmpeg=version, clips=clips), indent=2)+"\n",
                                           encoding="utf-8")
    if args.compare:
        # Match by frame index. Show the same central crop at the Deck's scale.
        graph = ("[0:v]trim=start_frame=1110:end_frame=1230,setpts=PTS-STARTPTS,"
                 "scale=1280:640:flags=lanczos:in_range=pc:out_range=tv,format=yuv420p,"
                 "crop=640:512,setsar=1[a];[1:v]trim=start_frame=1118:end_frame=1238,"
                 "setpts=PTS-STARTPTS,crop=640:512,setsar=1[b];[a][b]hstack=inputs=2:shortest=1[v]")
        rate = str(FIELD_HZ/2)
        ff(tool, "-r:v", rate, "-i", sources[2], "-r:v", rate, "-i", args.output/"movies/2.mkv",
           "-filter_complex", graph, "-map", "[v]", "-an", "-c:v", "libx264", "-crf", "13",
           "-threads", "4", "-pix_fmt", "yuv420p", "-movflags", "+faststart", args.output/"comparison.mp4")


if __name__ == "__main__":
    try:
        main()
    except subprocess.CalledProcessError as error:
        raise SystemExit(error.stderr[-1700:].decode(errors="replace")) from error
