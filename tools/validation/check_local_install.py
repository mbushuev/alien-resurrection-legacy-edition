"""Smoke-test copies of the user's USA saves without configuring a disc manually."""
import argparse
from pathlib import Path
import re
import shutil
import struct
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("game", type=Path)
parser.add_argument("states", type=Path)
parser.add_argument("out", type=Path)
args = parser.parse_args()
args.out.mkdir()
for src in sorted(args.states.glob("*.state")):
    folder = args.out / src.stem
    folder.mkdir()
    state = folder / "test.state"
    shutil.copyfile(src, state)
    data = state.read_bytes()
    marker = data.rfind(b"HOST")
    assert marker >= 0
    start = struct.unpack_from("<q", data, marker+4)[0]
    with (folder/"run.log").open("xb") as f:
        subprocess.run([args.game.resolve(), "--headless", "--save-dir", ".", "--profile", "legacy",
                        "--renderer", "hw", "--gpu-driver", "vulkan", "--scale", "2",
                        "--skip-intro", "--modern-controls", "--loc", "ru", "--modern-lighting",
                        "--path-tracing", "--pgxp-depth", "--load-state", "800:test.state",
                        "--frames", str(start+5)], cwd=folder, stdout=f, stderr=subprocess.STDOUT,
                       timeout=65, check=True)
    lines = (folder/"run.log").read_text(encoding="utf-8", errors="replace")
    matches = re.findall(r"^\[I state\] loaded .*", lines, re.MULTILINE)
    assert matches and state.read_bytes() == data, src.name
    print(src.name, start, matches[-1], flush=True)
