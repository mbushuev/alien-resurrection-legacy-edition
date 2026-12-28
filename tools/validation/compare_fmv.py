"""Private, muted, full pixel 60 Hz crops of the two encoded movie packs.
Supply old folder, new folder, output.mp4, then the ffmpeg executable.
"""
from pathlib import Path
import subprocess
import sys
import tempfile

old, new, out, exe = sys.argv[1:]
# Movie, reference frame, crop left, crop top. Timings are zero-based.
samples = [(0,332,320,192), (1,84,0,64), (2,285,122,98), (2,648,124,92),
           (2,2489,72,0), (2,3670,266,64), (3,144,480,64), (20,380,64,64),
           (30,358,320,64), (40,76,290,64)]
def run(*args, **kw):
    subprocess.run([exe, "-hide_banner", "-nostdin", "-loglevel", "error", "-n", *args],
                   check=True, **kw)

with tempfile.TemporaryDirectory(dir=Path(out).resolve().parent) as tmp:
    folder = Path(tmp)
    segments = []
    for i, (clip, mid, x, y) in enumerate(samples):
        files = []
        first = (mid-72)//60
        start = mid-72-first*60
        for pack in (old, new):
            files.extend(["-ss", str(first), "-i", Path(pack)/"movies"/f"{clip}.mkv"])
        s = f"trim=start_frame={start}:end_frame={start+144},setpts=N/60/TB,crop=640:512:{x}:{y},setsar=1"
        graph = f"[0:v]{s}[a];[1:v]{s}[b];[a][b]hstack=inputs=2:shortest=1[out]"
        run(*files, "-filter_complex", graph, "-map", "[out]", "-r", "60", "-an",
            "-c:v", "libx264", "-threads", "5", "-preset", "fast", "-crf", "12",
            "-pix_fmt", "yuv420p", folder/f"{i}.mp4")
        segments.append(f"file '{i}.mp4'\n")
    (folder/"clips.txt").write_text("".join(segments), encoding="ascii")
    run("-f", "concat", "-safe", "1", "-i", folder/"clips.txt", "-an", "-c", "copy",
        "-movflags", "+faststart", out)
