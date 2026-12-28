"""Exercise Reborn camera with both guest invert states, using a local US save."""
import argparse
from pathlib import Path
import shutil
import struct
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("game", type=Path)
parser.add_argument("state", type=Path)
parser.add_argument("out", type=Path)
args = parser.parse_args()
data = args.state.read_bytes()
offset = data.rfind(b"HOST")
assert offset > 0
start = struct.unpack_from("<q", data, offset + 4)[0]
assert start > 810
args.out.mkdir()
shutil.copyfile(args.state, args.out/"test.state")
values = {}
for name, invert, direction in (("up", 0, 0), ("up_inv", 1, 0), ("down", 1, 255)):
    cmd = [args.game.resolve(), "--save-dir", ".", "--profile", "reborn", "--renderer", "hw",
           "--gpu-driver", "vulkan", "--headless", "--skip-intro", "--loc", "ru", "--trace-controls",
           "--load-state", "800:test.state", "--frames", str(start+66),
           "--poke", f"{start+4}:80096BCA:{invert}:1", "--stick", f"{start+10}:18:128:128:128:{direction}",
           "--shot", f"{start+8}:{name}-before.png", "--shot", f"{start+34}:{name}-after.png"]
    for field in (8, 24, 34, 48):
        cmd.extend(["--dump-ram", f"{start+field}:{name}-{field}.ram"])
    with (args.out/(name+".log")).open("xb") as f:
        subprocess.run(cmd, check=True, stdout=f, stderr=subprocess.STDOUT, cwd=args.out, timeout=100)
    for field in (8, 24, 34, 48):
        ram = (args.out/f"{name}-{field}.ram").read_bytes()
        player = struct.unpack_from("<I", ram, 0xa49e8)[0] & 0x1fffff
        cmd_y = struct.unpack_from("<i", ram, 0xbdbe4)[0]
        assert player and ram[0x96bca] == invert
        values[name, field] = cmd_y
        print(name, start+field, invert, cmd_y, flush=True)
for field in (8, 24, 34, 48):
    assert values["up", field] == values["up_inv", field]
assert values["up", 24] < 0 < values["down", 24]
assert all(values[name, field] == 0 for name in ("up", "down") for field in (34, 48))
# The command sign alone doesn't prove the original game applied it correctly.
def image(name):
    return (args.out/(name+"-after.png")).read_bytes()

assert image("up") == image("up_inv") and image("up") != image("down")
