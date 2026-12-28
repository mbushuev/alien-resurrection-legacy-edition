"""Motion-compensated finishing pass for US 2.STR, native-rate D baseline only."""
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

from fmv_intro_predict import baseline, original, H, W, N
from fmv_intro_trial import encode_intro
from prepare_fmv import ff


def ramp(x, low, high):
    t = ((x-low)/(high-low)).clamp(0, 1)
    return t*t*(3-2*t)


def blur(x, k):
    return F.avg_pool2d(x, k, 1, k//2, count_include_pad=False)


def coarse(x, k=5):
    # Filter low frequencies separately to preserve the light in the transfer.
    small = F.avg_pool2d(x, 4, 4)
    return F.interpolate(blur(small, k), scale_factor=4, mode="bilinear", align_corners=False)


def luma(x):
    return .299*x[:, :1]+.587*x[:, 1:2]+.114*x[:, 2:]


def grid(h, w, device):
    row = 2*(torch.arange(h, device=device)+.5)/h-1
    col = 2*(torch.arange(w, device=device)+.5)/w-1
    y, x = torch.meshgrid(row, col, indexing="ij")
    return torch.stack((x, y), -1)[None]


def sample(x, where, mode="bilinear"):
    return F.grid_sample(x, where, mode=mode, padding_mode="border", align_corners=False)


def follow(pairs, start, direction, size, base):
    # Vector units are 1/64 of a half-resolution pixel. Reject cuts,
    # out-of-bounds samples and motion not confirmed by the reverse flow.
    reverse = int(direction == -1)
    i = start-reverse
    field = pairs[i:i+size]
    ok = (field[:, 0, 0, 0, 0] != -32768).view(-1, 1, 1, 1)
    v = field[:, reverse]/32.
    r = field[:, 1-reverse]/32.
    scale = v.new_tensor((2/W, 2/H))
    loc = base+v*scale
    error = v+sample(r.permute(0, 3, 1, 2), loc).permute(0, 2, 3, 1)
    trust = (1-ramp(error.square().sum(-1), .35, 10.))[:, None]*ok
    return (v*scale).permute(0, 3, 1, 2), trust


def consensus(ref, candidate, pairs):
    # Centre plus two pictures on either side. Compose coordinates before
    # resampling, so each neighbouring picture is interpolated only once.
    size = len(ref)-4
    low_grid = grid(H//4, W//4, ref.device)
    full_grid = grid(H, W, ref.device)
    features = torch.cat((ref, candidate), 1)
    main = features[2:-2]
    accum = torch.zeros_like(main)
    total = torch.zeros_like(main[:, :1])
    for step in (1, -1):
        disp, valid = follow(pairs, 2, step, size, low_grid)
        for t in (1, 2):
            if t == 2:
                more, trust = follow(pairs, 2+step, step, size, low_grid)
                next_grid = low_grid+disp.permute(0, 2, 3, 1)
                valid = valid*sample(trust, next_grid)*.67
                disp = disp+sample(more, next_grid)
            flow = F.interpolate(disp, scale_factor=4, mode="bilinear", align_corners=False)
            where = full_grid+flow.permute(0, 2, 3, 1)
            offset = 2+t*step
            near = sample(features[offset:offset+size], where, "bicubic")
            diff = near-main
            confidence = F.interpolate(valid, scale_factor=4, mode="bilinear", align_corners=False)
            confidence *= (where.abs().amax(-1) < 1).unsqueeze(1)
            # Reject disocclusions. Do not copy a strong neighbour over a
            # missing eye, moving tool, fade, steam or flashing light.
            error = diff[:, :1].abs()
            confidence *= (1-ramp(blur(error, 5), 3., 19.))*(1-ramp(error, 9., 36.))
            accum += diff*confidence
            total += confidence
    update = accum/(total+1.05)
    return main[:, :1]+.72*update[:, :1], main[:, 1:]+update[:, 1:]


def face_windows(indices, device):
    # Smooth masks only control the strength. No face pixels or expressions
    # are supplied by a portrait generator. Coordinates are in the D frame.
    y, x = np.ogrid[:H, :W]
    masks = np.zeros((len(indices), 1, H, W), np.float32)
    for n, i in enumerate(indices):
        if 832 <= i < 885:
            cx, cy, rx, ry = 600, 300, 103, 134
            weight = np.clip((i-832)/17, 0, 1)
        elif 885 <= i < 1090:
            curve = np.array([[885, 355, 197], [896, 392, 171], [926, 485, 131],
                              [966, 575, 168], [996, 613, 250], [1026, 630, 306],
                              [1056, 642, 355], [1089, 643, 364]])
            cx, cy = [np.interp(i, curve[:, 0], v) for v in curve.T[1:]]
            rx, ry, weight = 106, 122, np.clip((1090-i)/22, 0, 1)
        elif 1210 <= i < 1262:
            cx, cy, rx, ry = 400-(i-1230), 123-(i-1230)*4.9, 178, 186
            weight = np.clip(min(i-1210, 1262-i)/12, 0, 1)
        else:
            continue
        masks[n, 0] = weight*np.exp(-1.6*(((x-cx)/rx)**2+((y-cy)/ry)**2))
    return torch.from_numpy(masks).to(device)


def merge(d, raw, prediction, pairs, indices):
    y = luma(d) if d.shape[1] == 3 else d
    source = luma(raw)
    small = F.avg_pool2d(y, 4, 4)
    # The source helps on very small features already suppressed by D.
    # Do not let a single 8x8 MDEC block decide a contour.
    signal = F.interpolate((source-small).clamp(-12., 12.), scale_factor=4,
                           mode="bicubic", align_corners=False)
    diff = prediction-y
    detail = diff-coarse(diff)
    body = blur(detail, 3)
    detail = .40*detail+.60*body
    low = coarse(y)
    extent = F.max_pool2d(small, 3, 1, 1)+F.max_pool2d(-small, 3, 1, 1)
    extent = F.interpolate(blur(extent, 3), scale_factor=4, mode="bilinear", align_corners=False)
    support = ramp(extent, 5., 43.)
    daylight = ramp(low, 3., 26.)
    limit = 2.5+support*34
    # Compress large changes continuously. Full-strength GAN estimates
    # crush black detail and give eyelids and fine bars light outlines.
    bounded = limit*torch.tanh(detail/limit)
    # Keep quiet areas clean even near the edge of a busy patch.
    local = F.max_pool2d(y, 9, 1, 4)+F.max_pool2d(-y, 9, 1, 4)
    activity = ramp(blur(local, 5), 6., 31.)
    candidate = ((.24+.57*support)*daylight*bounded+.23*signal)*activity
    base, vote = consensus(y, candidate, pairs)
    # Sub-code variation in near-flat backgrounds can be visible as
    # scintillation on a dark display. Avoid filtering across contours.
    quiet = 1-ramp(local[2:-2], 3., 13.)
    base = base + .64*quiet*(blur(base, 5)-base)
    faces = face_windows(indices, y.device)
    # During the fast rack focus the single-frame model mistakes the
    # defocused nose and cheek for a flat silhouette. Reduce that proposal
    # and rely more on measured same-shot detail in this small region.
    rack = torch.as_tensor(np.clip(np.minimum((indices-1199)/11., (1254-indices)/11.),
                                  0., 1.), device=y.device, dtype=y.dtype).view(-1, 1, 1, 1)
    vote *= 1-.77*rack*ramp(faces, .01, .35)
    proposed = base+vote
    # Small local contrast recovery on faces only. No global sharpening.
    band = proposed-coarse(proposed, 9)
    proposed += faces*(.20*vote+5.0*torch.tanh(band/20.))
    return proposed


def focus_reference(exe, path, prediction):
    # A rack focus, not a cut. 1243 retains both the closed eyelids and lips.
    # Register a later, clearer sample from this same take to each earlier one.
    raw = ff(exe, "-v", "error", "-i", path, "-an", "-vf",
             "trim=start_frame=1218:end_frame=1252,crop=480:480:150:0",
             "-fps_mode", "passthrough", "-pix_fmt", "gray", "-f", "rawvideo", "-").stdout
    frames = np.frombuffer(raw, np.uint8).reshape(34, 480, 480)
    template = frames[-1, :155, 105:345].copy()
    guide = frames[-1, :205, 75:375].astype(np.float32)
    detail = prediction[1243, :205, 225:525].astype(np.float32)-guide
    donor = guide+.29*np.clip(detail-cv2.GaussianBlur(detail, (0, 0), 6), -24, 24)
    yy, xx = np.ogrid[:205, :300]
    feather = np.clip(np.minimum(yy/20., (204-yy)/50.), 0, 1)
    feather = feather*np.clip(np.minimum(xx/50., (299-xx)/50.), 0, 1)
    result = {}
    for j in range(1, 33):
        dist = 33-j
        guess = np.array([[1., 0., 105+dist], [0., 1., dist*5.3]], np.float32)
        blurry = cv2.GaussianBlur(template, (0, 0), max(1, dist*.30))
        score, mat = cv2.findTransformECC(blurry, frames[j], guess, cv2.MOTION_AFFINE,
                                          (3, 60, 1e-5), None, 5)
        if score < .985 or not .9 < np.linalg.det(mat[:, :2]) < 1.3:
            raise ValueError(f"Untrusted alignment at {1210+j}")
        mat[:, 2] -= mat[:, 0]*30
        def warp(x):
            return cv2.warpAffine(x, mat, (480, 480), flags=cv2.INTER_CUBIC)
        weight = .62*min(1., j/11., dist/8.)
        # Keep the lens transition. Fade the donor in and out at both ends.
        result[j+1210] = warp(donor), warp(feather.astype(np.float32)).clip(0, 1)*weight
    return result


def refocus(proposed, indices, references):
    for j, i in enumerate(indices):
        if i not in references:
            continue
        detail, weight = references[i]
        region = proposed[j, 0, :480, 150:630]
        delta = torch.from_numpy(detail).to(region.device)-region
        region += delta.clamp(-33., 33.)*torch.from_numpy(weight).to(region.device)


def chunks(frames, batch):
    # Two frames of context on each side including across batch boundaries.
    carry = None
    for i, current in frames:
        if carry is None:
            carry = np.concatenate([current[:1], current[:1], current])
            continue
        yield i-batch, np.concatenate([carry, current[:2]])
        carry = np.concatenate([carry[-2:], current])
    yield i, np.concatenate([carry, carry[-1:], carry[-1:]])


def inputs(rgb, raw, prediction, flow, first, device):
    actual = np.arange(first, first+len(rgb)-4)
    around = np.arange(first-2, first+len(rgb)-2).clip(0, N-1)
    pairs = flow[around[:-1].clip(0, N-2)].copy()
    pairs[around[:-1] == around[1:]] = -32768
    def load(x):
        return torch.from_numpy(x).to(device).float().permute(0, 3, 1, 2)
    return (load(rgb), load(raw[around]), load(prediction[around, :, :, None]),
            torch.from_numpy(pairs).to(device).float(), actual)


def colour_planes(planar, pairs, y):
    # Work directly with D's original 4:2:0 samples. The SR model never
    # supplies chroma. Reduce tiny changes only when both luma and colour agree.
    count = len(planar)-4
    planes = torch.from_numpy(planar[:, H*W:]).to(y.device).float().reshape(-1, 2, H//2, W//2)
    mid = planes[2:-2]
    low_grid = grid(H//4, W//4, y.device)
    chroma_grid = grid(H//2, W//2, y.device)
    low = F.avg_pool2d(y, 2, 2)
    update = torch.zeros_like(mid)
    for step in (1, -1):
        disp, valid = follow(pairs, 2, step, count, low_grid)
        flow = F.interpolate(disp, scale_factor=2, mode="bilinear", align_corners=False)
        where = chroma_grid+flow.permute(0, 2, 3, 1)
        off = 2+step
        diff = sample(planes[off:off+count], where)-mid
        lum = sample(low[off:off+count], where)-low[2:-2]
        conf = F.interpolate(valid, scale_factor=2, mode="bilinear", align_corners=False)
        conf *= (where.abs().amax(-1) < 1).unsqueeze(1)
        conf *= (1-ramp(lum.abs(), 5., 23.))*(1-ramp(diff.abs().amax(1, keepdim=True), 2., 9.))
        update += .30*conf*diff
    return mid+update


@torch.inference_mode()
def run(args):
    cv2.setNumThreads(1)
    raw = original(args.ffmpeg, args.intro)
    flow = np.memmap(args.flow, dtype=np.int16, mode="r").reshape(N-1, 2, H//4, W//4, 2)
    pred = np.memmap(args.prediction, dtype=np.uint8, mode="r").reshape(-1, H, W)
    if len(pred) != N:
        raise ValueError("Incomplete prediction")
    references = focus_reference(args.ffmpeg, args.baseline, pred)
    start = time.monotonic()
    with encode_intro(args.ffmpeg, args.intro, args.output, "D+motion", "RRDB+same-shot",
                      pixel_format="yuv420p") as stream:
        frames = baseline(args.ffmpeg, args.baseline, args.batch, planar=True)
        for first, planar in chunks(frames, args.batch):
            y = planar[:, :W*H].reshape(-1, H, W, 1)
            tensors = inputs(y, raw, pred, flow, first, "cuda")
            tensors[0].sub_(16).mul_(255/219)
            proposed = merge(*tensors)
            refocus(proposed, tensors[-1], references)
            chroma = colour_planes(planar, tensors[-2], tensors[0])
            video = 16+(219/255)*proposed.clamp(0, 255)
            out = torch.cat((video.flatten(1), chroma.flatten(1)), dim=1)
            if not torch.isfinite(out).all():
                raise FloatingPointError(first)
            data = out.clamp_(0, 255).round_().byte()
            stream.write(memoryview(data.contiguous().cpu().numpy()).cast("B"))
            if first % 240 == 0:
                print(first, round(time.monotonic()-start, 2), flush=True)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("intro", "baseline", "prediction", "flow", "output"):
        parser.add_argument(name, type=Path)
    parser.add_argument("--ffmpeg", default="ffmpeg")
    parser.add_argument("--batch", type=int, choices=[4, 6, 8], default=6)
    run(parser.parse_args())
