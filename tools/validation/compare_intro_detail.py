"""Show B, C and D at 1:1, retaining every frame of seven native-rate windows."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

# First encoded frame (includes eight head holds), x, y. All YUV420-aligned.
SHOTS = [(110, 280, 152), (462, 400, 282), (920, 296, 0), (1016, 270, 90),
         (1208, 148, 0), (1787, 354, 100), (2393, 272, 146)]
LENGTH = 75


def offsets(axis):
    result = str(SHOTS[-1][axis])
    for i in reversed(range(len(SHOTS)-1)):
        result = f"if(lt(n,{LENGTH*(i+1)}),{SHOTS[i][axis]},{result})"
    return result


def compare(args, directory):
    select = "+".join(f"between(n,{first},{first+LENGTH-1})" for first, _, _ in SHOTS)
    panels = []
    cmd = [str(args.ffmpeg.resolve()) if args.ffmpeg.is_file() else str(args.ffmpeg),
           "-nostdin", "-loglevel", "error", "-n", "-xerror"]
    names = ["B    /    SCUNet + EDSR", "C    /    DeBink + EDSR", "D    /    DeBink + Nomos"]
    for i, path in enumerate(args.files):
        cmd.extend(["-i", str(path.resolve())])
        panels.append(f"[{i}:v]select='{select}',crop=480:340:'{offsets(1)}':'{offsets(2)}',"
                      "settb=expr=1/16934400,setpts=N*566107,setsar=1,pad=480:380:0:40:color=0x12191b,"
                      f"drawtext=fontfile=label.ttf:text='{names[i]}':fontsize=19:fontcolor=0xcaebe3:"
                      f"x=18:y=(40-text_h)/2[p{i}]")
    graph = ";".join(panels) + ";[p0][p1][p2]hstack=inputs=3:shortest=1,"
    # Framesync can choose a microsecond time base. Restore exact native ticks.
    graph += "settb=expr=1/16934400,setpts=N*566107,split[video][s];"
    graph += "[s]select='eq(n,37)+eq(n,114)+eq(n,242)+eq(n,335)+eq(n,417)'[shots]"
    dest = args.output.resolve()
    shutil.copyfile(args.font, directory/"label.ttf")
    cmd.extend(["-filter_complex", graph, "-map", "[video]", "-an", "-fps_mode", "passthrough",
                "-enc_time_base:v", "filter", "-c:v", "libx264", "-threads", "5", "-preset", "fast",
                "-crf", "11", "-pix_fmt", "yuv420p", "-movflags", "+faststart",
                "-video_track_timescale", "16934400", str(dest/"Compare-BCD.mp4"),
                "-map", "[shots]", "-fps_mode", "passthrough", str(dest/"BCD-%d.png")])
    subprocess.run(cmd, check=True, cwd=directory)
    result = subprocess.run([cmd[0], "-nostdin", "-hide_banner", "-xerror", "-i",
                             str(dest/"Compare-BCD.mp4"), "-vf", "showinfo", "-f", "null", "-"],
                            stderr=subprocess.PIPE, check=True)
    pts = [int(value) for value in re.findall(rb"\bn:\s*\d+\s+pts:\s*(\d+)", result.stderr)]
    if (b"config in time_base: 1/16934400," not in result.stderr or
            pts != [566107*i for i in range(len(SHOTS)*LENGTH)]):
        raise ValueError("Unexpected frame cadence in the comparison")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs=3, type=Path)
    parser.add_argument("--ffmpeg", type=Path, default=Path("ffmpeg"))
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--font", type=Path, required=True)
    options = parser.parse_args()
    with tempfile.TemporaryDirectory(dir=options.output) as folder:
        compare(options, Path(folder))
