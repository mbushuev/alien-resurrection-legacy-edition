"""Check the actual authored camera paths against local US game MAP triangles.

Run with four private 2 MiB --dump-ram snapshots in chapter order. No game
data is embedded. Requires NumPy. Intentional cuts are not camera movements.
"""
import argparse
from pathlib import Path
import re
import struct

import numpy as np


def triangles(file, expected):
    ram = file.read_bytes()
    if len(ram) != 2**21:
        raise ValueError(f"{file} must be a 2 MiB RAM snapshot")

    def ptr(at):
        return struct.unpack_from("<I", ram, at)[0] & 0x1fffff

    def word(at):
        return struct.unpack_from("<H", ram, at)[0]

    if word(0xa4612) != expected:
        raise ValueError(f"{file} must be section {expected:04x}")
    m = ptr(0xa4758)
    vertices = np.frombuffer(ram, "<i2", word(m+40)*6, ptr(m)).reshape(-1, 6)[:, :3]
    tri = np.frombuffer(ram, "<u2", word(m+42)*10, ptr(m+4)).reshape(-1, 10)[:, :3] // 3
    quad = np.frombuffer(ram, "<u2", word(m+44)*6, ptr(m+8)).reshape(-1, 6)[:, :4] // 3
    return vertices[np.vstack([tri, quad[:, :3], quad[:, 1:]])].astype(float)


def poses(keys, duration):
    if keys[0, 0] != 0 or keys[-1, 0] != duration or (np.diff(keys[:, 0]) <= 0).any():
        raise ValueError("Keys must be strictly ordered and span the whole cut")
    for t in np.arange(duration*60)/60:
        i = np.searchsorted(keys[:, 0], t, side="right")-1
        p, a, b, q = keys[[max(i-1, 0), i, i+1, min(i+2, len(keys)-1)]]
        h = b[0]-a[0]
        v = (t-a[0])/h
        k = 1-v
        left = (b-p)/(b[0]-p[0])
        right = (q-a)/(q[0]-a[0])
        yield a+(b-a)*v*v*(3-2*v)+h*v*k*(k*left-v*right)


def crossings(eye, faces):
    # Broad-phase along the whole shot, then double-sided segment/triangle tests.
    subset = faces[((faces.max(axis=1) >= eye.min(axis=0)-1) &
                    (faces.min(axis=1) <= eye.max(axis=0)+1)).all(axis=1)]
    a = subset[:, 0]
    e, w = subset[:, 1]-a, subset[:, 2]-a
    delta = np.diff(eye, axis=0)
    for start in range(0, len(delta), 64):
        d = delta[start:start+64, None, :]
        s = eye[start:start+len(d), None, :]-a
        r = np.cross(d, w)
        det = (e*r).sum(-1)
        valid = abs(det) > 1e-7
        det[~valid] = 1.0
        u = (s*r).sum(-1)/det
        z = np.cross(s, e)
        v = (d*z).sum(-1)/det
        t = (w*z).sum(-1)/det
        hit = valid & (u >= 0) & (v >= 0) & (u+v <= 1) & (t >= 0) & (t <= 1)
        yield from start + np.where(hit.any(1))[0]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ram", nargs=4, type=Path, help="0101 0201 0102 0309")
    data = parser.parse_args()
    source = (Path(__file__).resolve().parents[2]/"src/runtime/auriga.c").read_text("utf-8")
    paths = dict(re.findall(r"static const Mark (path\d+)\[\]=\{(.*?)\};", source, re.S))
    cuts = re.findall(r"SHOT\((\d+),(\d+),(\d+),[^)]+,(path\d+)\)", source)
    if not cuts or len(cuts) != len(paths):
        raise SystemExit("Unable to read all shots")
    maps = [triangles(p, n) for p, n in zip(data.ram, (0x101, 0x201, 0x102, 0x309))]
    errors = total = 0
    for chapter, room, duration, name in cuts:
        keys = np.array([[float(n) for n in re.findall(r"-?\d+(?:\.\d+)?", row)]
                         for row in paths[name].strip().splitlines()])
        samples = np.array(list(poses(keys, int(duration))))
        eye = samples[:, 1:4]
        aim = samples[:, 4:]-eye
        pitch = np.degrees(np.arctan2(aim[:, 1], np.linalg.norm(aim[:, ::2], axis=1)))
        hits = list(crossings(eye, maps[int(chapter)]))
        errors += len(hits) + int(np.max(abs(pitch)) > 25)
        total += len(eye)
        print(name, "trigger", room, "pitch %.1f..%.1f" % (pitch.min(), pitch.max()),
              "crossing ticks", hits[:10])
    print(total, "poses,", errors, "issues")
    if errors:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
