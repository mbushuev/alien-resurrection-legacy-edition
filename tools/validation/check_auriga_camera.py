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
    raw = np.frombuffer(ram, "<u2", word(m+44)*6, ptr(m+8)).reshape(-1, 6)
    quad = raw[:, :4] // 3
    wet = ((expected == 0x309) & (raw[:, 4] == 160) & (raw[:, 5] == 0x4200)
           & (vertices[quad, 1] == 762).all(axis=1))
    solid = quad[~wet]
    water = quad[wet]
    return (vertices[np.vstack([tri, solid[:, :3], solid[:, 1:]])].astype(float),
            vertices[np.vstack([water[:, :3], water[:, 1:]])].astype(float))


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


def check_chase(path, chase, first_tick):
    """Guard composition against aiming back at an empty part of the room."""
    start = None
    actors = {}
    with path.open(encoding="utf-8", errors="replace") as stream:
        for line in stream:
            if line.startswith("[I Auriga] begin 0101 at "):
                start = int(line.split()[-1])
            if start is None or not line.startswith("[I actor] "):
                continue
            frame, _, kind, _, x, y, z = map(int, line[10:].split()[:7])
            if kind in (13, 21):
                actors.setdefault(frame-start, {}).setdefault(kind, []).append(
                    np.array([x, y, z])/4096)
    if not actors:
        raise ValueError("No chase trace, use --auriga-hall --trace-actors")
    # Horizontal angles to the actor roots only. These do not test clipping,
    # pose extents, occlusion, or the projection on arbitrary aspect ratios.
    both = tracked = 0
    for tick, (_, x, _, z, tx, _, tz) in enumerate(chase, first_tick):
        def angle(point):
            px, _, pz = point
            det = (tx-x)*(pz-z) - (tz-z)*(px-x)
            dot = (tx-x)*(px-x) + (tz-z)*(pz-z)
            return abs(np.degrees(np.arctan2(det, dot)))
        live = actors.get(tick, {})
        near = min(map(angle, live.get(21, [])), default=180)
        runners = sum(angle(p) < 36 for p in live.get(13, []))
        if near < 30:
            tracked += 1
            if runners >= 2:
                both += 1
    print("Chase ticks within 30 degrees of warrior", tracked, "with two runners within 36", both)
    # Follow the pursuer for at least 90% and frame the group for half.
    return int(tracked < .9*len(chase) or both < .5*len(chase))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ram", nargs=4, type=Path, help="0101 0201 0102 0309")
    parser.add_argument("--chase", type=Path, help="--auriga-hall --trace-actors log")
    data = parser.parse_args()
    source = (Path(__file__).resolve().parents[2]/"src/runtime/auriga.c").read_text("utf-8")
    paths = dict(re.findall(r"static const Mark (path\d+)\[\]=\{(.*?)\};", source, re.S))
    cuts = re.findall(r"SHOT\((\d+),(\d+),(\d+),[^)]+,(path\d+)\)", source)
    if not cuts or len(cuts) != len(paths):
        raise SystemExit("Unable to read all shots")
    maps = [triangles(p, n) for p, n in zip(data.ram, (0x101, 0x201, 0x102, 0x309))]
    errors = total = 0
    chase = []
    first_tick = 0
    for chapter, room, duration, name in cuts:
        keys = np.array([[float(n) for n in re.findall(r"-?\d+(?:\.\d+)?", row)]
                         for row in paths[name].strip().splitlines()])
        samples = np.array(list(poses(keys, int(duration))))
        if name == "path0":
            first_tick = len(samples)
        if name in ("path1", "path2", "path3"):
            chase.extend(samples)
        eye = samples[:, 1:4]
        aim = samples[:, 4:]-eye
        pitch = np.degrees(np.arctan2(aim[:, 1], np.linalg.norm(aim[:, ::2], axis=1)))
        solid, water = maps[int(chapter)]
        hits = list(crossings(eye, solid))
        # The incoming and outgoing segments may share a key on the surface.
        wet = list(crossings(eye, water))
        entries = [int(t) for i, t in enumerate(wet) if not i or wet[i-1]+1 < t]
        expected = [300, 840] if name == "path9" else []
        if len(entries) != len(expected) or any(abs(a-b) > 1 for a, b in zip(entries, expected)):
            errors += 1
        if entries or expected:
            print(name, "water crossings", entries, "expected near", expected)
        errors += len(hits) + int(np.max(abs(pitch)) > 25)
        total += len(eye)
        print(name, "trigger", room, "pitch %.1f..%.1f" % (pitch.min(), pitch.max()),
              "crossing ticks", hits[:10])
    if data.chase:
        errors += check_chase(data.chase, chase, first_tick)
    print(total, "poses,", errors, "issues")
    if errors:
        raise SystemExit(1)


if __name__ == "__main__":
    main()
