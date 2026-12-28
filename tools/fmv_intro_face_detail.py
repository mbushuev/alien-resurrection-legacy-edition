"""Source-only neural luma candidates in three face shots of the US intro."""
import argparse
from pathlib import Path
import sys
import time

if sys.path[0] == str(Path(__file__).resolve().parent):
    sys.path.append(sys.path.pop(0))

import numpy as np
import torch
from spandrel import ModelLoader

from fmv_intro_predict import check, RRDB
from fmv_intro_external import E_SHA, HEAD
from prepare_fmv import ff


def candidates(tool, baseline, guide, weights, output):
    check(weights, RRDB)
    check(baseline, E_SHA)
    start = time.monotonic()
    rgb = ff(tool, "-v", "error", "-threads", "3", "-i", baseline, "-an", "-vf",
             f"trim=start_frame={HEAD+810}:end_frame={HEAD+1270},scale=320:160:flags=area",
             "-fps_mode", "passthrough", "-pix_fmt", "rgb24", "-f", "rawvideo", "-").stdout
    clean = np.frombuffer(rgb, np.uint8).reshape(460, 160, 320, 3).astype(np.float32)
    with np.load(guide) as fields:
        diff = fields["residual"][810:1270].astype(np.float32)/7
        confidence = fields["valid"][810:1270].astype(np.float32)/255
    # One spatially fixed source window per cut. No face detector, no
    # synthesized landmarks. Expand the low-contrast glass shot before SR.
    state = torch.load(weights, map_location="cpu", weights_only=True)
    net = ModelLoader().load_from_state_dict(state.get("params_ema", state)).model
    net = net.eval().half().to("cuda", memory_format=torch.channels_last)
    windows = {}
    for first, last, x, y, w, h, contrast in [
        (830, 885, 96, 22, 104, 100, 2.45),
        (885, 1092, 48, 0, 164, 136, 1.),
        (1208, 1264, 20, 0, 156, 108, 1.),
    ]:
        roi = np.s_[first-810:last-810, y:y+h, x:x+w]
        # Feed aligned low-resolution samples at their native pixel spacing.
        delta = (255/219)*diff[roi]*(.23+.82*confidence[roi])
        data = clean[roi]+delta[:, :, :, None]
        pivot = 151. if contrast > 1 else 128.
        data = (data-pivot)*contrast+128.
        out = []
        for i in range(0, len(data), 8):
            b = torch.from_numpy(data[i:i+8]).cuda().permute(0, 3, 1, 2)
            v = net((b/255.).clamp(0, 1).half().contiguous(memory_format=torch.channels_last))
            lum = (v[:, 0]*.299+v[:, 1]*.587+v[:, 2]*.114).float()
            lum = ((lum*255-128.)/contrast+pivot)*(219/255)+16
            if not torch.isfinite(lum).all():
                raise FloatingPointError(first+i)
            out.append(lum.clamp(16, 235).round().byte().cpu().numpy())
        windows[f"{first}_{x*4}_{y*4}"] = np.concatenate(out)
        print(first, last-1, round(time.monotonic()-start, 1), flush=True)
    with output.open("xb") as f:
        np.savez(f, **windows)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("baseline", "guide", "weights", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--ffmpeg", default="ffmpeg")
    args = p.parse_args()
    with torch.inference_mode():
        candidates(args.ffmpeg, args.baseline, args.guide, args.weights, args.output)
