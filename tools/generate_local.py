"""Generate private recompilation sources for the USA disc without extracting assets."""
import argparse
from pathlib import Path
import struct
import subprocess
import sys
import tempfile

from extract_iso import Disc, parse_dir


def generate(programs, out):
    tools = Path(__file__).resolve().parent
    with tempfile.TemporaryDirectory(dir=out) as temp:
        for name, prefix, end, extra in [
            ("ALIEN.BIN", "ALIEN", "80091300", ["--extra-code", "800a4a2c:800a8680"]),
            ("SLUS_006.33", "SLUS", "8001dc20", ["--split", "4"]),
        ]:
            data = programs[name]
            if not data.startswith(b"PS-X EXE"):
                raise ValueError(f"Invalid {name}")
            exe = Path(temp)/name
            exe.write_bytes(data)
            # HookEntryInt resumes at the caller's next instruction.
            # Identify the PsyQ setjmp thunk by its A0(13h) BIOS call
            # even without a separate PsyQ signature database.
            stub = struct.pack("<III", 0x240a00a0, 0x01400008, 0x24090013)
            base = struct.unpack_from("<I", data, 0x18)[0] | 0x80000000
            code = data[2048:2048+int(end, 16)-base]
            sites = [base+i for i in range(0, len(code), 4) if code.startswith(stub, i)]
            if not sites:
                raise ValueError(f"Missing BIOS setjmp in {name}")
            syms = Path(temp)/"symbols.txt"
            syms.write_text("".join(f"{a:08x} setjmp\n" for a in sites), encoding="ascii")
            subprocess.run([sys.executable, "-B", tools/"recomp.py",
                            "--syms", syms, "--exe", exe, "--code-end", end, "--prefix", prefix,
                            "--out", out/prefix.lower(),
                            "--overrides", tools/f"overrides_{prefix.lower()}.txt", *extra],
                           check=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("track1", type=Path)
    parser.add_argument("out", type=Path, help="new local directory for generated sources")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=False)
    disc = Disc(args.track1)
    try:
        pvd = disc.data(16)
        if pvd[1:6] != b"CD001":
            parser.error("Expected a raw Mode 2 USA Track 1 file")
        root = pvd[156:]
        files = []
        parse_dir(disc, struct.unpack_from("<I", root, 2)[0],
                  struct.unpack_from("<I", root, 10)[0], "", files)
        entries = {name.split(";")[0].strip("/"): (lba, size) for name, lba, size in files}
        if not {"SLUS_006.33", "ALIEN.BIN"} <= entries.keys():
            parser.error("Expected SLUS-00633")
        programs = {}
        for name in ("SLUS_006.33", "ALIEN.BIN"):
            lba, size = entries[name]
            programs[name] = b"".join(disc.data(lba+i) for i in range((size+2047)//2048))[:size]
        generate(programs, args.out)
    finally:
        disc.f.close()


if __name__ == "__main__":
    main()
