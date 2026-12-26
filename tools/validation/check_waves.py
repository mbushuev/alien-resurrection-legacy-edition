"""Audit the raw type-250 wave parameters on a USA Track 1 file, in memory."""
import argparse
from collections import Counter
from pathlib import Path
import re
import struct


def scan(track, visit=None):
    def read(offset, size):
        out = bytearray()
        while len(out) < size:
            sector, skip = divmod(offset+len(out), 2048)
            # SLUS-00633 PACK.BIN starts at data sector 364.
            track.seek((364+sector)*2352+24+skip)
            n = min(2048-skip, size-len(out))
            data = track.read(n)
            if len(data) != n:
                raise ValueError("Truncated PACK.BIN")
            out.extend(data)
        return out

    def u32(data, pos):
        return struct.unpack_from("<I", data, pos)[0]

    count = u32(read(0, 4), 0)
    if not 0 < count <= 65535:
        raise ValueError("Expected USA raw Track 1")
    waves, wads = [], 0
    for name, size, offset in struct.iter_unpack("<12sII", read(4, 20*count)):
        name = name.split(b"\0")[0].decode("ascii", "replace")
        if not re.fullmatch(r"L\d\dS\d\d\.WAD", name):
            continue
        wads += 1
        if size <= 2048:
            continue
        header = read(offset, 2048)
        end = offset+size
        offset += 2048
        for k in range(u32(header, 16)):
            tag, n = struct.unpack_from("<4sI", header, 32+8*k)
            if tag[::-1].strip(b"\0 ") == b"RAT" and n >= 16:
                if offset+n > end:
                    raise ValueError(f"{name} RAT outside WAD")
                buf = read(offset, n)
                table = u32(buf, 8)
                if table+4 <= n:
                    _, groups = struct.unpack_from("<HH", buf, table)
                    pos = table+4
                    for _ in range(groups):
                        amount, room = struct.unpack_from("<HH", buf, pos)
                        pos += 4
                        for _ in range(amount):
                            obj, _, _, mask, delay, left, alive = struct.unpack_from("<HHhHHHh", buf, pos+36)
                            if visit is not None:
                                visit(name, room, buf, pos)
                            if obj == 250:
                                waves.append((name[:6], room, mask, delay, left, alive))
                            pos += 60
            offset += (n+2047) & ~2047
    return wads, waves


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("track", type=Path)
    args = parser.parse_args()
    with args.track.open("rb") as track:
        wads, waves = scan(track)
    print("section room mask delay count alive")
    for row in waves:
        print(*row)
    expected = Counter({
        ("L07S04", 1, 2, 15, -1): 1, ("L07S04", 1, 5, 15, -1): 1,
        ("L07S08", 16, 0, 65535, 10): 2, ("L07S09", 1, 15, 20, -1): 2,
        ("L08S04", 1, 3, 10, 2): 1, ("L08S04", 1, 2, 10, 3): 1,
    })
    sections = {k[0] for k in expected}
    selected = Counter((s, *rest) for s, _, *rest in waves if s in sections)
    if (wads, len(waves)) != (111, 19) or selected != expected:
        raise ValueError(f"Unexpected wave layout: {wads} WADs, {len(waves)} spawners, {selected}")
    print("Verified 111 WADs, 19 spawners, 8 balance targets")


if __name__ == "__main__":
    main()
