"""Compare a stripped private Windows build with a locally installed executable."""
import argparse
import hashlib
from pathlib import Path
import struct
from zipfile import ZipFile


def sections(path):
    data = path.read_bytes()
    pos, = struct.unpack_from("<I", data, 60)
    if data[pos:pos+4] != b"PE\0\0":
        raise ValueError("Expected a PE executable")
    count, = struct.unpack_from("<H", data, pos+6)
    optional, = struct.unpack_from("<H", data, pos+20)
    blobs = {}
    for i in range(count):
        k = pos + 24 + optional + i*40
        name = data[k:k+8].rstrip(b"\0").decode()
        size, offset = struct.unpack_from("<II", data, k+16)
        if name in blobs or offset + size > len(data):
            raise ValueError("Invalid section")
        blobs[name] = data[offset:offset+size]
    return blobs


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("reference", type=Path)
    parser.add_argument("installed", type=Path)
    parser.add_argument("payload", type=Path)
    parser.add_argument("--repeat", type=Path, help="another installation of this setup")
    args = parser.parse_args()
    control = sections(args.reference)
    local = sections(args.installed)
    for name in sorted(control.keys() | local.keys()):
        if control.get(name) != local.get(name):
            raise ValueError("Mismatch in " + name)
    print("Matching PE sections", len(control), len(local[".text"]), hashlib.sha256(local[".text"]).hexdigest())
    if args.repeat:
        if args.repeat.read_bytes() != args.installed.read_bytes():
            raise ValueError("Identical installs produced different executables")
        print("Identical executable", hashlib.sha256(args.repeat.read_bytes()).hexdigest())
    with ZipFile(args.payload) as archive:
        names = archive.namelist()
        if archive.testzip() or len(set(names)) != len(names):
            raise ValueError("Invalid payload")
        for path in names:
            if path.lower().endswith((".cue", ".bin", ".state", ".iso", ".c", ".mcr", "game_code.a",
                                      "alienresurrectionreborn.exe", "slus_006.33")):
                raise ValueError(path)
        print("Payload inventory OK", len(names))


if __name__ == "__main__":
    main()
