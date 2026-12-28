"""Local 4x restoration and motion-compensated 60 Hz output for personal US STRs.
Uses trusted local Practical-RIFE 4.25 Lite code and either single-frame
or multi-frame 4x restoration. No downloads or game installation writes.
"""
import argparse
from fractions import Fraction
import hashlib
import json
import math
from pathlib import Path
import subprocess
import sys
import time

# Keep tools/dis.py behind Python's standard-library dis module.
if sys.path[0] == str(Path(__file__).resolve().parent):
    sys.path.append(sys.path.pop(0))

import numpy as np
import torch
import torch.nn.functional as F
from spandrel import ModelLoader

from prepare_fmv import CLIPS, FIELD_HZ, ff, measure, pcm


def weights(path):
    return torch.load(path, map_location="cpu", weights_only=True)


class Neural:
    def __init__(self, args):
        sys.path[:0] = [str(args.practical_rife.resolve()), str(args.rife.resolve())]
        from IFNet_HDv3 import IFNet
        from model.warplayer import warp

        self.warp = warp
        # The model code builds its own per-shape grid on the active device.
        self.flow = IFNet()
        state = weights(args.rife / "flownet.pkl")
        params = {k.removeprefix("module."): v for k, v in state.items()}
        self.flow.load_state_dict({k: v for k, v in params.items()
                                   if not k.startswith(("teacher.", "caltime."))})
        self.flow.eval().cuda().half()
        self.video = self.sr = None
        if args.video_sr:
            from fmv_vsr import VideoSR
            self.video = VideoSR(args.video_sr)
        if args.sr:
            sr = ModelLoader().load_from_state_dict(weights(args.sr))
            if sr.scale != 4:
                raise ValueError("Expected a 4x model")
            self.sr = sr.eval().cuda().half()
        print(torch.__version__, torch.cuda.get_device_name(),
              "RealBasicVSR" if self.video else "", args.sr, flush=True)

    def enhance(self, batch):
        x = torch.from_numpy(batch).cuda().permute(0, 3, 1, 2).half() / 255
        y = self.sr(x).clamp(0, 1)
        # Match the original low-frequency colour and keep true blacks.
        base = F.interpolate(x.float(), scale_factor=4, mode="bicubic", align_corners=False)
        drift = F.avg_pool2d(y.float(), 8) - F.avg_pool2d(base, 8)
        y = y.float() - F.interpolate(drift, scale_factor=8, mode="bilinear", align_corners=False)
        return torch.lerp(base, y, 0.88).clamp(0, 1)

    def restore_shot(self, batch):
        y = self.video.restore(batch)
        if self.sr is None:
            return y
        # A low-weight second opinion on small features. Do not mix the
        # compressed source back into clean shadows, colours and gradients.
        for i in range(0, len(batch), 4):
            x = torch.from_numpy(batch[i:i+4]).cuda().permute(0, 3, 1, 2).half() / 255
            ref = self.sr(x).float().clamp_(0, 1)
            part = y[i:i+4]
            part.lerp_(ref, 0.35)
        return y

    def blend(self, left, right, ts):
        # Estimate bidirectional motion at 2x, then sample the original 4x
        # neural output once. Keep subpixel coordinates in float32.
        h, w = left.shape[-2:]
        pair = F.avg_pool2d(torch.cat((left, right), 1), 2)
        pair = F.pad(pair, (0, (-w//2) % 128, 0, (-h//2) % 128), mode="replicate")
        t = torch.as_tensor(ts, device=left.device, dtype=torch.float16).view(-1, 1, 1, 1)
        flows, mask, _ = self.flow(pair.half(), t, [32, 16, 8, 4, 1])
        def expand(z):
            return F.interpolate(z[..., :h//2, :w//2].float(), scale_factor=2,
                                 mode="bilinear", align_corners=False)
        flow = 2 * expand(flows[-1])
        mix = expand(mask)
        return self.warp(left, flow[:, :2]) * mix + self.warp(right, flow[:, 2:]) * (1 - mix)


def transition(a, b):
    # Score the change before SR so fine texture cannot trigger a false cut.
    diff = np.abs(a[::3, ::3].astype(np.int16) - b[::3, ::3])
    change = diff.mean()
    if change > 35 or (diff > 48).mean() > 0.26:
        return "cut"
    return "hold" if change < 0.3 else "motion"


def video_frames(net, raw, first, last, size):
    """Stream anchors. Context may cross a batch boundary, never a scene cut."""
    context = 8
    end = min(len(raw), last+2)  # include the right anchor for interpolation
    lo, hi = max(0, first-context), min(len(raw), end+context)
    cuts = [i for i in range(lo+1, hi) if transition(raw[i-1], raw[i]) == "cut"]
    for left, right in zip([lo]+cuts, cuts+[hi]):
        for i in range(max(first, left), min(end, right), size):
            start = max(left, i-context)
            stop = min(i+size, end, right)
            restored = net.restore_shot(raw[start:min(right, stop+context)])
            for frame in restored[i-start:stop-start]:
                yield frame


def anchor_batches(net, raw, first, last, size):
    source = video_frames(net, raw, first, last, 8*size) if net.video else None
    previous = None
    for i in range(first, last+1, size):
        stop = min(i+size, last+1)
        start = i + int(previous is not None)
        batch = raw[start:stop+1]
        if len(batch):
            block = (torch.stack([next(source) for _ in batch]) if source is not None
                     else net.enhance(batch))
            images = torch.cat((previous, block)) if previous is not None else block
        else:
            images = previous
        previous = images[-1:]
        yield i, stop, images


def to_bytes(tensor):
    return tensor.mul(255).round_().clamp_(0, 255).byte().permute(0, 2, 3, 1).contiguous().cpu().numpy()


def render(net, raw, rate, lead, start, end, size, stream):
    counts = dict(interpolated=0, protected_pairs=0, anchors=0, holds=0)
    # Exact output timestamps, including the fractional NTSC cadence.
    by_left = {}
    for n in range(start, end):
        pos = max(0, min(len(raw)-1, n * rate / 60 - lead))
        by_left.setdefault(int(pos), []).append(float(pos-int(pos)))
    first, last = min(by_left), max(by_left)
    clock = time.monotonic()
    for i, stop, images in anchor_batches(net, raw, first, last, size):
        values, left, ts = [], [], []
        for j in range(i, stop):
            cut = j == len(raw)-1 or transition(raw[j], raw[j+1]) != "motion"
            counts["protected_pairs"] += int(cut)
            for t in by_left[j]:
                if cut or t < .025 or t > .975:
                    values.append(images[j-i+int(t >= .5)])
                    counts["holds" if cut else "anchors"] += 1
                else:
                    values.append(None)
                    left.append(j-i)
                    ts.append(t)
        if ts:
            def interpolate():
                for k in range(0, len(ts), 6):
                    indices = torch.tensor(left[k:k+6], device="cuda")
                    yield from net.blend(images[indices], images[indices+1], ts[k:k+6])
            generated = interpolate()
            values = [next(generated) if x is None else x for x in values]
            counts["interpolated"] += len(ts)
        # A long logo hold can span hundreds of output frames.
        for k in range(0, len(values), 8):
            frames = to_bytes(torch.stack(values[k:k+8]))
            stream.write(memoryview(frames).cast("B"))
        if (i-first) % (size*50) == 0:
            print(f"  input {i}/{last}  {time.monotonic()-clock:.2f}s", flush=True)
    return counts


def process(args, net, mid):
    w, h, count, fields, samples = CLIPS[mid]
    src, = [f for f in args.masters.iterdir() if f.name.lower() == f"{mid}.str"]
    target = args.output/"movies"/f"{mid}.mkv"
    FF = args.ffmpeg
    clock = time.monotonic()
    raw = ff(FF, "-loglevel", "error", "-i", src, "-map", "0:v:0", "-fps_mode", "passthrough",
             "-pix_fmt", "rgb24", "-f", "rawvideo", "-").stdout
    frames = np.frombuffer(raw, np.uint8).reshape(count, h, w, 3).copy()
    del raw
    audio = pcm(FF, src)
    if len(audio) != samples*4:
        raise ValueError(f"{mid}: changed XA length")
    if mid == 2:
        if audio[113*37800*4:].strip(b"\0"):
            raise ValueError("Unexpected sound in intro padding")
        audio = audio[:113*37800*4]
    rate = FIELD_HZ / fields
    lead = {0: 2, 1: 2, 2: 8}.get(mid, 0)
    length = max((count+lead)/rate, Fraction(len(audio), 4*37800) + (Fraction(1, 8) if mid != 2 else 0))
    start, end = args.preview or (0, math.ceil(length*60))
    if not (0 <= start < end <= math.ceil(length*60)):
        raise ValueError("Bad preview interval")
    cmd = [FF, "-nostdin", "-v", "error", "-xerror", "-n", "-f", "rawvideo", "-pix_fmt", "rgb24",
           "-video_size", f"{4*w}x{4*h}", "-framerate", "60", "-i", "pipe:0", "-i", src,
           "-map", "0:v:0", "-map", "1:a:0", "-c:v", "libx264", "-threads", "6",
           "-preset", "veryfast", "-crf", "14", "-pix_fmt", "yuv420p", "-color_range", "tv",
           "-af", f"atrim=start_sample={start*630}:end_sample={min(len(audio)//4,end*630)},asetpts=PTS-STARTPTS",
           "-c:a", "pcm_s16le", target]
    print(f"Clip {mid}, {start}..{end} at 60 fps")
    with subprocess.Popen(cmd, stdin=subprocess.PIPE) as encoder:
        with encoder.stdin:
            info = render(net, frames, rate, lead, start, end, args.batch, encoder.stdin)
        if encoder.wait():
            raise RuntimeError("Encoder failed")
    pts = measure(FF, target, 4*w, 4*h, end-start, output=True)
    delta = max(abs(t-i*1000/60) for i,t in enumerate(pts))
    audio = audio[start*630*4:end*630*4]
    if delta > .5 or pcm(FF, target) != audio:
        raise ValueError("Output timing or PCM mismatch")
    with target.open("rb") as f:
        digest = hashlib.sha256()
        for block in iter(lambda: f.read(1024*1024), b""):
            digest.update(block)
    info.update(id=mid, frames=end-start, width=w*4, height=h*4, max_pts_ms=delta,
                sha256=digest.hexdigest(), pcm=hashlib.sha256(audio).hexdigest(),
                elapsed=round(time.monotonic()-clock, 2))
    print(info, flush=True)
    return info


@torch.inference_mode()
def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("masters", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--video-sr", type=Path, help="MMagic 4x RealBasicVSR wogan checkpoint")
    parser.add_argument("--sr", type=Path, help="4x still model, optional detail reference with --video-sr")
    for name in ("practical-rife", "rife"):
        parser.add_argument("--"+name, type=Path, required=True)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--batch", type=int, default=4, choices=range(1, 9))
    parser.add_argument("--ids", nargs="+", type=int, choices=CLIPS, default=list(CLIPS))
    parser.add_argument("--preview", type=int, nargs=2, metavar=("START", "END"))
    args = parser.parse_args()
    if not (args.sr or args.video_sr):
        parser.error("Provide --sr, --video-sr, or both")
    args.output.mkdir()
    (args.output/"movies").mkdir()
    net = Neural(args)
    results = []
    for mid in args.ids:
        results.append(process(args, net, mid))
        (args.output/"checks.json").write_text(json.dumps(results, indent=2)+"\n", encoding="utf-8")


if __name__ == "__main__":
    main()
