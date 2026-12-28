"""Recover persistent details from multiple images of the same subject in 2.STR."""
from pathlib import Path
import sys

if sys.path[0] == str(Path(__file__).resolve().parent):
    sys.path.append(sys.path.pop(0))

import cv2
import numpy as np

from fmv_intro_external import HEAD
from prepare_fmv import ff


def crop(tool, path, start, end, x, y, w, h, raw=False):
    offset = 0 if raw else HEAD
    vf = f"trim=start_frame={start+offset}:end_frame={end+offset},crop={w}:{h}:{x}:{y}"
    if raw:
        vf += ",scale=iw:ih:in_range=pc:out_range=tv,format=yuv420p"
    data = ff(tool, "-v", "error", "-i", path, "-an", "-vf", vf+",extractplanes=y",
              "-fps_mode", "passthrough", "-pix_fmt", "gray", "-f", "rawvideo", "-").stdout
    return np.frombuffer(data, np.uint8).reshape(end-start, h, w).astype(np.float32)


def bandpass(x, sigma=7):
    return x-cv2.GaussianBlur(x, (0, 0), sigma)


def register(a, b, guess):
    return cv2.findTransformECC(a, b, guess, cv2.MOTION_AFFINE, (3, 70, 1e-5), None, 5)


def tank(tool, baseline, intro):
    # During the push-in the head is still and its subpixel position varies.
    # Solve one latent detail band in frame 876 coordinates. Project it back
    # onto each original sampling grid to avoid magnifying a single MDEC block.
    e = crop(tool, baseline, 842, 885, 480, 156, 240, 240)
    low = crop(tool, intro, 842, 885, 120, 39, 60, 60, raw=True)
    mid = 876-842
    yy, xx = np.ogrid[:240, :240]
    ellipse = ((xx-103)/47)**2+((yy-136)/52)**2
    feather = np.clip(1.36-ellipse, 0, 1).astype(np.float32)
    feather = cv2.GaussianBlur(feather, (0, 0), 5.)
    mats = {}
    for direction in (1, -1):
        m = np.eye(2, 3, dtype=np.float32)
        for k in range(mid, len(e) if direction == 1 else -1, direction):
            try:
                score, m = register(e[mid], e[k], m.copy())
            except cv2.error:
                break
            if score < .95 or not .72 < np.linalg.det(m[:, :2]) < 1.28:
                break
            mats[k] = m
    if len(mats) < 14:
        raise ValueError(f"Only {len(mats)} matching tank frames")

    def warp(y, mat, inverse=False):
        flags = cv2.INTER_CUBIC | (cv2.WARP_INVERSE_MAP if inverse else 0)
        return cv2.warpAffine(y, mat, (240, 240), flags=flags, borderMode=cv2.BORDER_REPLICATE)

    master = e[mid].copy()
    keep = {k: m for k, m in mats.items() if k >= 10}
    for iteration in range(6):
        accum, weight = np.zeros_like(master), np.zeros_like(master)
        for k, m in keep.items():
            projected = cv2.resize(warp(master, m), (60, 60), interpolation=cv2.INTER_AREA)
            error = bandpass(low[k]-projected, 2.5)
            delta = warp(cv2.resize(error, (240, 240), interpolation=cv2.INTER_CUBIC), m, True)
            trust = 1/(1+(delta/6)**2)
            accum += trust*delta
            weight += trust
        master += .77*accum/np.maximum(1., weight)
        master = cv2.GaussianBlur(master, (3, 3), .43)

    # Roll off large changes and preserve each image's lighting and haze.
    fine = bandpass(master, 2.5)
    recovered = bandpass(master, 10)+.67*fine+.35*bandpass(master, 6)
    result = {}
    for k, m in mats.items():
        scale = np.clip((k-min(mats))/10, 0, 1)
        delta = warp(recovered, m)-bandpass(e[k], 10)
        # The affine fit is only accurate in the central facial plane.
        # Discard steep silhouette changes where parallax would double the cheek.
        gradient = cv2.morphologyEx(e[k], cv2.MORPH_GRADIENT, np.ones((13, 13), np.uint8))
        locked = np.clip((27.-gradient)/12., 0, 1)
        value = (scale*warp(feather, m)*locked*9.*np.tanh(delta/13)).astype(np.float32)
        result[842+k] = (480, 156, value)
    print("tank", len(result), min(result), max(result), flush=True)
    return result


def rack(tool, baseline):
    # A thin band from the last focused image in this take. Preserve the
    # lens transition and blend continuously into the original close-up.
    e = crop(tool, baseline, 1210, 1244, 150, 0, 480, 480)
    template = e[-1, :155, 105:345].copy()
    guide = e[-1, :205, 75:375]
    detail = bandpass(guide, 6)
    yy, xx = np.ogrid[:205, :300]
    mask = np.clip(np.minimum(yy/20., (204-yy)/50.), 0, 1)
    mask = mask*np.clip(np.minimum(xx/50., (299-xx)/50.), 0, 1)
    result = {}
    for j in range(1, 33):
        dist = 33-j
        guess = np.array([[1., 0., 105+dist], [0., 1., dist*5.3]], np.float32)
        blurry = cv2.GaussianBlur(template, (0, 0), max(1, dist*.30))
        score, m = register(blurry, e[j], guess)
        if score < .975 or not .9 < np.linalg.det(m[:, :2]) < 1.3:
            raise ValueError(f"Rejected rack alignment at {1210+j}")
        m[:, 2] -= m[:, 0]*30
        def warp(x):
            return cv2.warpAffine(x, m, (480, 480), flags=cv2.INTER_CUBIC)
        alpha = min(1., j/13., dist/8.)
        delta = warp(detail)-bandpass(e[j], 6)
        value = alpha*warp(mask.astype(np.float32)).clip(0, 1)*12.*np.tanh(delta/21.)
        result[j+1210] = (150, 0, value)
    return result
