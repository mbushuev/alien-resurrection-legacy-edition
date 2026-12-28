"""Intro F. Motion-gated restoration of native-rate E using MDEC and measured gains."""
import argparse
from pathlib import Path
import sys
import time

if sys.path[0] == str(Path(__file__).resolve().parent):
    sys.path.append(sys.path.pop(0))

import cv2
import numpy as np
import torch
import torch.nn.functional as F

from fmv_intro_calibrate import motion
from fmv_intro_external import E_SHA
from fmv_intro_predict import baseline, check, H, N, SOURCE, W
from fmv_intro_restore import (blur, chunks, coarse, colour_planes, consensus,
                               face_windows, ramp)
from fmv_intro_trial import encode_intro
from fmv_intro_reproject import tank, rack
from prepare_fmv import ff


def load_fields(guide, faces):
    with np.load(guide) as src:
        g, d, valid = (src[k] for k in ("gain", "residual", "valid"))
    if g.shape != (N, H//16, W//16) or d.shape != valid.shape or d.shape != (N, H//4, W//4):
        raise ValueError("Unexpected calibration dimensions")
    with np.load(faces) as src:
        windows = {tuple(map(int, key.split("_"))): src[key] for key in src}
    return g, d, valid, windows


def proposal(y, gain, detail, valid):
    # Work in studio luma units throughout. Guide changes a local coefficient,
    # never the direction of an edge. On a flat input this term stays zero.
    small = F.avg_pool2d(y, 4)
    spread = F.max_pool2d(small, 3, 1, 1)+F.max_pool2d(-small, 3, 1, 1)
    strength = ramp(blur(spread, 3), 4., 25.)
    slope = F.interpolate(gain, scale_factor=4, mode="bilinear", align_corners=False)
    reliable = strength*(.15+.85*valid)
    # Restore a portion of the discarded signal. Temper the highest-contrast
    # slats and edges, where a positional error creates a second outline.
    amount = (.18+.93*slope.clamp(max=1.))*reliable*(1-.88*ramp(spread, 19., 78.))
    source = amount*(detail-.36*blur(detail, 3))
    added = F.interpolate(source, scale_factor=4, mode="bicubic", align_corners=False)
    carry = F.interpolate(torch.cat((reliable, slope), 1), scale_factor=4,
                          mode="bilinear", align_corners=False)
    band = blur(y, 3)-coarse(y, 5)
    clarity = (.27+.48*carry[:, 1:])*carry[:, :1]*11.*torch.tanh(band/10.)
    # Let coherent mid-sized details stand out even when lit by a dim lamp.
    # Limit gain on bright high-contrast boundaries and on very dark flats.
    soft = coarse(y, 9)
    light = ramp(soft, 17., 30.)*(1-ramp(soft, 67., 122.))
    body = blur(y, 5)-soft
    projected = torch.tanh(body/8.)*carry[:, :1]*light*(2.+2.8*carry[:, 1:])
    return added+clarity+projected


def portrait(y, candidate, indices, windows):
    # Blend only the new frequency bands. Limit the neural proposal near
    # the rack focus, where the original itself has deliberately soft edges.
    if indices[-1] < 830 or indices[0] >= 1264:
        return
    mask = face_windows(indices, y.device)
    for (first, x, z), images in windows.items():
        keep = (indices >= first) & (indices < first+len(images))
        if not keep.any():
            continue
        _, h, w = images.shape
        positions = np.flatnonzero(keep)
        sl = np.s_[positions[0]:positions[-1]+1, :, z:z+h, x:x+w]
        pred = torch.from_numpy(images[indices[keep]-first]).to(y.device).float()[:, None]
        src = y[sl]
        window = ramp(mask[sl], .025, .48)
        # Match local brightness and suppress long gradients from the network.
        diff = pred-src
        detail = diff-coarse(diff, 9)
        band = blur(src, 3)-coarse(src, 9)
        if first == 830:
            weight, lim, boost = .87, 14., .62
        elif first == 885:
            weight, lim, boost = .98, 22., .39
        else:
            weight, lim, boost = .13, 11., .28
        local = weight*lim*torch.tanh(detail/lim)+boost*9*torch.tanh(band/9)
        if first == 885:
            # Give fine ridges in the brows and lips more local contrast.
            # The lighting is clipped on one side of the face.
            rim = blur(src, 3)-blur(src, 11)
            local += 4.*torch.tanh(rim/7.)*(1.-ramp(src, 191., 234.))
        candidate[sl].lerp_(local, window)


def enhance(planar, first, fields, flow, device):
    g, d, valid, windows, references = fields
    indices = np.arange(first-2, first+len(planar)-2).clip(0, N-1)
    pairs = flow[indices[:-1].clip(0, N-2)].copy()
    pairs[indices[:-1] == indices[1:]] = -32768
    pairs = torch.from_numpy(pairs).to(device).float()
    def load(values, scale):
        return torch.from_numpy(values[indices]).to(device).float()[:, None]/scale
    y = torch.from_numpy(planar[:, :H*W]).to(device).float().reshape(-1, 1, H, W)
    candidate = proposal(y, load(g, 160), load(d, 7), load(valid, 255))
    portrait(y, candidate, indices, windows)
    for n, index in enumerate(indices):
        if index in references:
            x, z, addition = references[index]
            h, w = addition.shape
            candidate[n, 0, z:z+h, x:x+w] += torch.from_numpy(addition).to(device)
    stable, delta = consensus(y, candidate, pairs)
    # Regularize only where the other exposures align. Preserve the current
    # picture for fast highlights, shadows moving across skin and occlusions.
    base = y[2:-2].lerp(stable, .92)
    flat = 1-ramp((F.max_pool2d(base, 9, 1, 4)+F.max_pool2d(-base, 9, 1, 4)), 4., 14.)
    base = base.lerp(blur(base, 5), .72*flat)
    out = base+delta
    upper = F.max_pool2d(base, 7, 1, 3)
    lower = -F.max_pool2d(-base, 7, 1, 3)
    out = torch.minimum(out, upper+1.6)
    out = torch.maximum(out, lower-1.6)
    chroma = colour_planes(planar, pairs, y)
    # Smooth only small chroma variations, never hard colour boundaries.
    average = blur(chroma, 3)
    chroma = chroma.lerp(average, .52*(1.-ramp((chroma-average).abs(), 1., 3.)))
    result = torch.cat((out.clamp(16, 235).flatten(1), chroma.flatten(1)), dim=1)
    if not torch.isfinite(result).all():
        raise FloatingPointError(first)
    return result.round().byte().contiguous().cpu().numpy()


def pilot(args, fields, motion_pairs):
    # Inspect unencoded output and E at the same instant, at native pixel size.
    check(args.baseline, E_SHA)
    for frame, x, y in [(501, 202, 380), (884, 404, 154), (964, 360, 32),
                        (1034, 444, 182), (1238, 226, 0), (1829, 440, 290)]:
        data = ff(args.ffmpeg, "-v", "error", "-i", args.baseline, "-an", "-vf",
                  f"trim=start_frame={frame-2}:end_frame={frame+3}",
                  "-fps_mode", "passthrough", "-pix_fmt", "yuv420p", "-f", "rawvideo", "-").stdout
        planar = np.frombuffer(data, np.uint8).reshape(5, -1).copy()
        result = enhance(planar, frame-8, fields, motion_pairs, "cuda")
        def patch(f):
            return cv2.cvtColor(f.reshape(3*H//2, W), cv2.COLOR_YUV2BGR_I420)[y:y+260, x:x+400]
        yield np.hstack((patch(planar[2]), patch(result[0])))


@torch.inference_mode()
def run(args):
    check(args.intro, SOURCE)
    cv2.setNumThreads(1)
    fields = load_fields(args.guide, args.faces)
    check(args.baseline, E_SHA)
    references = tank(args.ffmpeg, args.baseline, args.intro)
    references.update(rack(args.ffmpeg, args.baseline))
    fields += (references,)
    flow = motion(args.flow)
    start = time.monotonic()
    if args.pilot:
        if args.output.exists() or args.output.suffix != ".png":
            raise ValueError("Supply a fresh .png path for the pilot")
        if not cv2.imwrite(str(args.output), np.vstack(list(pilot(args, fields, flow)))):
            raise OSError("Could not save proof")
        return
    with encode_intro(args.ffmpeg, args.intro, args.output, "E+aligned MDEC",
                      "Rhea contrast calibration+RRDB faces", pixel_format="yuv420p") as stream:
        images = baseline(args.ffmpeg, args.baseline, 6, planar=True, expected=E_SHA)
        for first, planar in chunks(images, 6):
            output = enhance(planar, first, fields, flow, "cuda")
            stream.write(memoryview(output).cast("B"))
            if first % 300 == 0:
                print(first, round(time.monotonic()-start, 1), flush=True)


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("intro", "baseline", "flow", "guide", "faces", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--ffmpeg", default="ffmpeg")
    p.add_argument("--pilot", action="store_true")
    run(p.parse_args())
