"""Calibrate source-supported local detail for intro F. US 2.STR only.

The reference is measured, never composited. The only reference-dependent
data passed to the renderer is a low-resolution positive contrast gain.
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import sys
import time

if sys.path[0] == str(Path(__file__).resolve().parent):
    sys.path.append(sys.path.pop(0))

import cv2
import numpy as np

from fmv_intro_external import E_SHA, HEAD
from fmv_intro_predict import check, H, N, SOURCE, W
from prepare_fmv import ff

RHEA_SHA = "896527e317c9babe8cb15305a4040ce773e77613102c254d6d0a1364f8b763cd"
h, w = H//4, W//4


def luminance(tool, path, digest):
    check(path, digest)
    vf = ("scale=iw:ih:in_range=pc:out_range=tv,format=yuv420p" if digest == SOURCE else
          f"trim=start_frame={HEAD}:end_frame={HEAD+N},scale={w}:{h}:flags=area,format=yuv420p")
    data = ff(tool, "-v", "error", "-threads", "3", "-i", path, "-an", "-filter_threads", "1",
              "-vf", vf+",extractplanes=y", "-fps_mode", "passthrough", "-pix_fmt", "gray",
              "-f", "rawvideo", "-").stdout
    return np.frombuffer(data, np.uint8).reshape(N, h, w)


def motion(file):
    return np.memmap(file, np.int16, mode="r", shape=(N-1, 2, h, w, 2))


def track(flow, i, step, pos, center):
    # DIS displacement stored at 2x source size in 1/64 pixel units.
    a = pos
    trust = np.ones((h, w), np.float32)
    for lag in range(1, 5):
        j = i+lag*step
        if not 0 <= j < N:
            break
        fields = flow[min(j-step, j)]
        if fields[0, 0, 0, 0] == -32768:
            break
        direct, reverse = fields[::step]
        delta = cv2.remap(direct, a, None, cv2.INTER_LINEAR).astype(np.float32)/128
        a = a+delta
        back = cv2.remap(reverse, a, None, cv2.INTER_LINEAR).astype(np.float32)/128
        trust *= np.clip(1.12-2.8*np.sum((back+delta)**2, axis=2), 0, 1)
        trust[(a[:, :, 0] < 1) | (a[:, :, 0] > w-2) | (a[:, :, 1] < 1) | (a[:, :, 1] > h-2)] = 0
        yield j, a, trust, lag
        if lag == 2 and not center:
            break


def band(a):
    return a-cv2.GaussianBlur(a, (13, 13), 2.2)


def response(s, e, r):
    # Local regression of lost source structure against the reference.
    # A strong uncorrelated feature in Rhea lowers confidence. There is
    # no term from which an edge absent from the source can be copied.
    a, b = [np.clip(band(f-e), -16., 16.) for f in (s, r)]
    def pool(v):
        return cv2.resize(cv2.blur(v, (9, 9)), (w//4, h//4), interpolation=cv2.INTER_AREA)
    u, v, t = pool(a*a), pool(b*b), np.maximum(0., pool(a*b))
    similarity = t/np.sqrt((u+2.)*(v+2.))
    return np.minimum(t/(u+2.), 1.35)*np.clip((similarity-.12)*2, 0, 1)


def prepare(tool, intro, efile, rfile, flowfile, target):
    t = time.perf_counter()
    cv2.setNumThreads(1)
    raw, e, r = [luminance(tool, p, digest) for p, digest in
                 ((intro, SOURCE), (efile, E_SHA), (rfile, RHEA_SHA))]
    flow = motion(flowfile)
    pos = np.indices((h, w), np.float32)[::-1].transpose(1, 2, 0).copy()
    print("planes", [(int(x.min()), int(x.max())) for x in (raw, e, r)], flush=True)

    def fuse(i):
        base, src, ref = (a[i].astype(np.float32) for a in (e, raw, r))
        gain = response(src, base, ref)
        detail = np.clip(band(src-base), -17., 17.)
        denom = np.ones_like(detail)
        total = detail.copy()
        for step in (1, -1):
            for j, p, trust, lag in track(flow, i, step, pos, 816 <= i <= 1090 or 1200 <= i <= 1262):
                near = cv2.remap(e[j], p, None, cv2.INTER_CUBIC)
                d = np.abs(near-base)
                trust *= np.clip(1.28-.080*cv2.blur(d, (3, 3)), 0, 1)
                err = band(raw[j].astype(np.float32)-e[j])
                proposal = cv2.remap(err, p, None, cv2.INTER_CUBIC)
                weight = trust*np.clip(1.2-d*.044, 0, 1)*(.87**(lag-1))
                total += weight*np.clip(proposal, -17., 17.)
                denom += weight
        return gain, total/denom, denom

    gains = np.empty((N, h//4, w//4), np.float32)
    residual = np.empty((N, h, w), np.int8)
    valid = np.empty_like(raw)
    with ThreadPoolExecutor(max_workers=5) as pool:
        for i, (g, y, d) in enumerate(pool.map(fuse, range(N))):
            gains[i] = g
            residual[i] = np.rint(y*7)
            valid[i] = np.rint(np.minimum(1., (d-1)*.34)*255)
            if i % 600 == 0:
                print(i, round(time.perf_counter()-t, 1), flush=True)
    # Tame local gain pumping. No averaging across cuts.
    smoothed = gains.copy()
    for i in range(N):
        span = [i]
        for sign in (-1, 1):
            for k in range(1, 4):
                j = i+sign*k
                if not 0 <= j < N or flow[min(j, j-sign), 0, 0, 0, 0] == -32768:
                    break
                span.append(j)
        smoothed[i] = .25*gains[i]+.75*gains[span].mean(0)
    print("gain p25/50/75/95", np.percentile(smoothed, [25, 50, 75, 95]))
    with target.open("xb") as f:
        np.savez(f, gain=np.rint(smoothed*160).astype(np.uint8),
                 residual=residual, valid=valid, base=e[810:1270])
    print("seconds", round(time.perf_counter()-t, 1))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    for name in ("intro", "baseline", "reference", "flow", "output"):
        p.add_argument(name, type=Path)
    p.add_argument("--ffmpeg", default="ffmpeg")
    args = p.parse_args()
    prepare(args.ffmpeg, args.intro, args.baseline, args.reference, args.flow, args.output)
