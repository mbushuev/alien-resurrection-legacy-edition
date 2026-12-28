"""Compare native-rate intro renders at 1:1, keeping every frame in each window."""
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
FOCUS = [(113, 314, 106), (466, 308, 192), (818, 286, 96), (897, 168, 0),
         (992, 320, 96), (1199, 94, 0), (1790, 248, 96), (2250, 284, 106)]


def offsets(axis, shots):
    result = str(shots[-1][axis])
    for i in reversed(range(len(shots)-1)):
        result = f"if(lt(n,{LENGTH*(i+1)}),{shots[i][axis]},{result})"
    return result


def compare(args, directory):
    if len(args.files) == 2:
        shots, width, height, tag = FOCUS, 640, 448, "DE"
        names = ["D    /    DeBink + Nomos", "E    /    Motion + Focus"]
        stills = [30, 110, 216, 259, 342, 414, 480, 558]
        if args.fusion:
            tag = "EF"
            names = ["E    /    Motion + Focus", "F    /    Source detail + motion"]
    else:
        shots, width, height, tag = SHOTS, 480, 340, "BCD"
        names = ["B    /    SCUNet + EDSR", "C    /    DeBink + EDSR", "D    /    DeBink + Nomos"]
        stills = [37, 114, 242, 335, 417]
    select = "+".join(f"between(n,{first},{first+LENGTH-1})" for first, _, _ in shots)
    panels = []
    cmd = [str(args.ffmpeg.resolve()) if args.ffmpeg.is_file() else str(args.ffmpeg),
           "-nostdin", "-loglevel", "error", "-n", "-xerror"]
    for i, path in enumerate(args.files):
        cmd.extend(["-i", str(path.resolve())])
        panels.append(f"[{i}:v]select='{select}',crop={width}:{height}:'{offsets(1, shots)}':'{offsets(2, shots)}',"
                      f"settb=expr=1/16934400,setpts=N*566107,setsar=1,pad={width}:{height+40}:0:40:color=0x12191b,"
                      f"drawtext=fontfile=label.ttf:text='{names[i]}':fontsize=19:fontcolor=0xcaebe3:"
                      f"x=18:y=(40-text_h)/2[p{i}]")
    links = "".join(f"[p{i}]" for i in range(len(panels)))
    graph = ";".join(panels) + f";{links}hstack=inputs={len(panels)}:shortest=1,"
    # Framesync can choose a microsecond time base. Restore exact native ticks.
    graph += "settb=expr=1/16934400,setpts=N*566107,split[video][s];"
    graph += "[s]select='" + "+".join(f"eq(n,{n})" for n in stills) + "'[shots]"
    dest = args.output.resolve()
    shutil.copyfile(args.font, directory/"label.ttf")
    cmd.extend(["-filter_complex", graph, "-map", "[video]", "-an", "-fps_mode", "passthrough",
                "-enc_time_base:v", "filter", "-c:v", "libx264", "-threads", "5", "-preset", "fast",
                "-crf", "11", "-pix_fmt", "yuv420p", "-movflags", "+faststart",
                "-video_track_timescale", "16934400", str(dest/f"Compare-{tag}.mp4"),
                "-map", "[shots]", "-fps_mode", "passthrough", str(dest/f"{tag}-%d.png")])
    subprocess.run(cmd, check=True, cwd=directory)
    result = subprocess.run([cmd[0], "-nostdin", "-hide_banner", "-xerror", "-i",
                             str(dest/f"Compare-{tag}.mp4"), "-vf", "showinfo", "-f", "null", "-"],
                            stderr=subprocess.PIPE, check=True)
    pts = [int(value) for value in re.findall(rb"\bn:\s*\d+\s+pts:\s*(\d+)", result.stderr)]
    if (b"config in time_base: 1/16934400," not in result.stderr or
            pts != [566107*i for i in range(len(shots)*LENGTH)]):
        raise ValueError("Unexpected frame cadence in the comparison")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("files", nargs="+", type=Path, help="D E or B C D in order")
    parser.add_argument("--ffmpeg", type=Path, default=Path("ffmpeg"))
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--font", type=Path, required=True)
    parser.add_argument("--fusion", action="store_true", help="Compare E and F instead of D and E")
    options = parser.parse_args()
    if options.fusion and len(options.files) != 2:
        parser.error("--fusion requires E and F")
    if len(options.files) not in (2, 3):
        parser.error("Provide D and E or B, C and D")
    with tempfile.TemporaryDirectory(dir=options.output) as folder:
        compare(options, Path(folder))
