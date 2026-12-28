"""Source-rate alternatives for the US intro, no frame interpolation.

Checkpoints and controls are documented in the matching experiment note.
Input always comes from 2.STR. No other clips or installation files are read.
"""
import argparse
from contextlib import contextmanager, ExitStack
from fractions import Fraction
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys
import time

if sys.path[0] == str(Path(__file__).resolve().parent):
    sys.path.append(sys.path.pop(0))  # Avoid shadowing stdlib dis.

import numpy as np
import torch
import torch.nn.functional as F
from spandrel import ModelLoader

from fmv_fastdvd import FastDVD
from prepare_fmv import CLIPS, FIELD_HZ, ff, measure, pcm

WEIGHTS = {
    "edsr.pt": "6b446fab734f4de74448d2fd1f3f990f5bae726e49dc7eff2ae9cefe444a1723",
    "scunet.pth": "fa78899ba2caec9d235a900e91d96c689da71c42029230c2028b00f09f809c2e",
    "swin.pth": "09fad24e32ae62722e1a055efde9921328f4137981bab0a42a4a3a806306c58e",
}


def checkpoint(path):
    if hashlib.sha256(path.read_bytes()).hexdigest() != WEIGHTS[path.name]:
        raise ValueError(f"Unexpected checkpoint {path}")
    return torch.load(path, weights_only=True, map_location="cpu")


class EDSR:
    """EDSR baseline x4, 16 residual blocks, published DIV2K mean shift."""
    def __init__(self, path):
        self.w = {k: v.cuda().half().contiguous(memory_format=(
            torch.channels_last if v.ndim == 4 else torch.contiguous_format))
            for k, v in checkpoint(path).items()}

    def conv(self, name, x):
        weight = self.w[name+".weight"]
        return F.conv2d(x, weight, self.w[name+".bias"], padding=weight.shape[2]//2)

    def __call__(self, x):
        x = x.half().contiguous(memory_format=torch.channels_last) * 255
        first = self.conv("head.0", self.conv("sub_mean", x))
        y = first
        for i in range(16):
            prefix = f"body.{i}.body."
            y = y + self.conv(prefix+"2", self.conv(prefix+"0", y).relu_())
        y = first + self.conv("body.16", y)
        for i in (0, 2):
            y = F.pixel_shuffle(self.conv(f"tail.0.{i}", y), 2)
        return self.conv("add_mean", self.conv("tail.1", y)).float() / 255


def neighbours(frames):
    """Five real images with the ends clamped independently in each shot."""
    proxy = frames[:, ::4, ::4].astype(np.int16)
    change = np.abs(np.diff(proxy, axis=0))
    cut = (change.mean((1, 2, 3)) > 28) | ((change > 42).mean((1, 2, 3)) > .24)
    borders = [0, *(np.flatnonzero(cut)+1), len(frames)]
    index = np.arange(len(frames))[:, None] + np.arange(-2, 3)
    for start, stop in zip(borders, borders[1:]):
        index[start:stop] = index[start:stop].clip(start, stop-1)
    return index


def bounded_detail(clean, restored):
    # A fixed reconstruction mix in every shot. No unsharp mask, CAS,
    # automatic contrast or scene-dependent gain. Limit edge overshoot
    # to the cleaned local colour range and cap the neural residual.
    def up(image, mode):
        return F.interpolate(image, scale_factor=4, mode=mode, align_corners=False)

    def ceiling(image):
        return up(F.max_pool2d(image, 3, 1, 1), "bilinear")

    low = up(clean, "bilinear")
    detail = (restored.float()-low).clamp(-0.09, 0.09)
    y = (low + .80*detail).minimum(ceiling(clean)).maximum(-ceiling(-clean))
    return y.clamp_(0, 1)


def model(path):
    return ModelLoader().load_from_state_dict(checkpoint(path)).eval().cuda()


@torch.inference_mode()
def frames(raw, args, indices):
    video = args.clean == "dvd"
    denoise = FastDVD(args.weights/"fast.pth") if video else model(args.weights/"scunet.pth").half()
    sr = EDSR(args.weights/"edsr.pt") if args.sr == "edsr" else model(args.weights/"swin.pth")
    positions = neighbours(raw) if video else None
    clock = time.monotonic()
    for i in range(0, len(indices), args.batch):
        batch = indices[i:i+args.batch]
        if video:
            window = torch.from_numpy(raw[positions[batch]]).cuda().permute(0, 1, 4, 2, 3).half()/255
            clean = denoise(window, args.sigma)
        else:
            x = torch.from_numpy(raw[batch]).cuda().permute(0, 3, 1, 2).half()/255
            clean = denoise(x.contiguous()).float().clamp_(0, 1)
        result = bounded_detail(clean, sr(clean))
        if not torch.isfinite(result).all():
            raise ValueError(f"Nonfinite output from batch beginning {batch[0]}")
        yield from result.mul_(255).round_().byte().permute(0, 2, 3, 1).contiguous().cpu().numpy()
        if i % (50*args.batch) == 0:
            print(i, len(indices), round(time.monotonic()-clock, 2), flush=True)


@contextmanager
def encode_intro(tool, src, out, clean, sr, sigma=None, *, pixel_format="rgb24"):
    width, height, count, fields, samples = CLIPS[2]
    rate = FIELD_HZ / fields
    audio = pcm(tool, src)
    cut = 113 * 37800 * 4
    if len(audio) != samples*4 or audio[cut:].strip(b"\0"):
        raise ValueError("Unexpected XA samples")
    audio = audio[:cut]
    total = math.ceil(113 * rate)
    lead, tail = 8, total-count-8
    if out.suffix.lower() != ".mkv" or out.exists() or out.with_suffix(".json").exists():
        raise ValueError(f"Supply a fresh .mkv path: {out}")
    vf = f"setsar=1,tpad=start_mode=clone:start={lead}:stop_mode=clone:stop={tail}"
    cmd = [tool, "-nostdin", "-v", "error", "-xerror", "-n", "-f", "rawvideo",
           "-pix_fmt", pixel_format, "-video_size", f"{4*width}x{4*height}", "-framerate", str(rate),
           "-i", "pipe:0", "-i", src, "-map", "0:v:0", "-map", "1:a:0", "-vf", vf,
           "-fps_mode", "passthrough", "-enc_time_base:v", "filter", "-c:v", "libx264",
           "-threads", "6", "-preset", "fast", "-crf", "13", "-pix_fmt", "yuv420p",
           "-color_range", "tv", "-c:a", "pcm_s16le", "-af", f"atrim=end_sample={len(audio)//4}",
           "-map_metadata", "-1", out]
    clock = time.monotonic()
    with subprocess.Popen(cmd, stdin=subprocess.PIPE) as encoder:
        yield encoder.stdin
        encoder.stdin.close()
        if encoder.wait():
            raise ValueError("Encoding failed")
    pts = measure(tool, out, width*4, height*4, total, output=True)
    error = max(abs(t-i*1000/rate) for i, t in enumerate(pts))
    if error > Fraction(1, 2) or pcm(tool, out) != audio:
        raise ValueError("Timestamps or audio differ")
    info = dict(source=src.name, rate=str(rate), fps=float(rate), source_frames=count, frames=total,
                lead=lead, end_hold=tail, interpolated=0, width=width*4, height=height*4,
                clean=clean, sr=sr, sigma=sigma,
                samples=len(audio)//4, pcm=hashlib.sha256(audio).hexdigest(),
                sha256=hashlib.sha256(out.read_bytes()).hexdigest(), max_pts_ms=float(error),
                seconds=round(time.monotonic()-clock, 2))
    print(info, flush=True)
    out.with_suffix(".json").write_text(json.dumps(info, indent=2)+"\n", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("intro", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--weights", type=Path, required=True)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--clean", choices=["dvd", "scunet", "temporal"], required=True)
    parser.add_argument("--sr", choices=["edsr", "swin"], default="edsr")
    parser.add_argument("--span-output", type=Path, help="Also write a Nomos variant of temporal EDSR")
    parser.add_argument("--batch", type=int, default=8, choices=range(1, 17))
    parser.add_argument("--sigma", type=float, default=10)
    parser.add_argument("--samples", action="store_true", help="Write diagnostic RGB24 frames only")
    args = parser.parse_args()
    tool, src, out = args.ffmpeg, args.intro, args.output
    if args.span_output and (args.clean != "temporal" or args.span_output.resolve() == out.resolve()):
        parser.error("--span-output requires --clean temporal and a distinct output path")
    if args.clean == "temporal" and (args.samples or args.sr != "edsr"):
        parser.error("Temporal restoration requires the full EDSR trial")
    if src.name.lower() != "2.str":
        parser.error("Supply the raw US 2.STR")
    width, height, count, _, _ = CLIPS[2]
    buf = ff(tool, "-v", "error", "-i", src, "-map", "0:v:0", "-fps_mode", "passthrough",
             "-pix_fmt", "rgb24", "-f", "rawvideo", "-").stdout
    raw = np.frombuffer(buf, np.uint8).reshape(count, height, width, 3)
    if args.clean == "temporal":
        from fmv_detail import detail_batches
        outputs = [(out, "edsr")]
        if args.span_output:
            outputs.append((args.span_output, "edsr+nomos"))
        denoise = model(args.weights/"scunet.pth").half()
        upsampler = EDSR(args.weights/"edsr.pt")
        batches = detail_batches(raw, neighbours(raw), np.arange(count), args.weights,
                                 denoise, upsampler, args.batch, bool(args.span_output))
        with ExitStack() as stack:
            streams = [stack.enter_context(encode_intro(tool, src, dest, "scunet+debink", method))
                       for dest, method in outputs]
            for batch in batches:
                for stream, pictures in zip(streams, batch):
                    if not torch.isfinite(pictures).all():
                        raise ValueError("Nonfinite network output")
                    data = (pictures*255).round().byte().permute(0, 2, 3, 1)
                    stream.write(memoryview(data.contiguous().cpu().numpy()).cast("B"))
        return
    if args.samples:
        with out.open("xb") as f:
            for picture in frames(raw, args, [134, 947, 1235, 1821, 630, 2415, 1680, 2835]):
                f.write(picture)
        return

    with encode_intro(tool, src, out, args.clean, args.sr,
                      args.sigma if args.clean == "dvd" else None) as stream:
        for picture in frames(raw, args, np.arange(count)):
            stream.write(picture)


if __name__ == "__main__":
    main()
