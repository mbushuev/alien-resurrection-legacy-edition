"""Exercise native Vulkan shadow options, localization and the Reborn save loader."""
import argparse
from pathlib import Path
import re
import shutil
import struct
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("game", type=Path)
parser.add_argument("state", type=Path)
parser.add_argument("out", type=Path)
parser.add_argument("--menus", action="store_true")
args = parser.parse_args()
args.out.mkdir()
exe = args.game.resolve(strict=True)
data = args.state.read_bytes()
offset = data.rfind(b"HOST")
assert offset > 0
start = struct.unpack_from("<q", data, offset+4)[0]
modes = [
    ("maps", ["--no-ray-tracing", "--no-path-tracing"], (0, 1)),
    ("plain", ["--no-ray-tracing", "--no-path-tracing", "--no-dynamic-shadows"], (0, 0)),
    ("rt", ["--ray-tracing", "--no-path-tracing"], (0, 1)),
    ("pt_maps", ["--path-tracing", "--no-path-shadows"], (0, 1)),
    ("pt_traced", ["--path-tracing", "--path-shadows"], (1, 0)),
    ("pt_off", ["--path-tracing", "--path-shadows", "--no-dynamic-shadows"], (0, 0)),
    ("soft", ["--no-contrast-lighting", "--no-ray-tracing", "--no-path-tracing"], (0, 1)),
]
base = [exe, "--save-dir", ".", "--profile", "reborn", "--renderer", "hw", "--gpu-driver", "vulkan"]
for name, flags, expected in modes:
    folder = args.out/name
    folder.mkdir()
    shutil.copyfile(args.state, folder/"test.state")
    cmd = base + ["--headless", "--scale", "2", "--skip-intro", "--loc", "ru", "--pgxp-depth",
                  "--force-flashlight", "--trace-lighting", "--load-state", "800:test.state",
                  "--frames", str(start+62), "--shot", f"{start+54}:frame.png", *flags]
    with (folder/"run.log").open("xb") as f:
        subprocess.run(cmd, check=True, stdout=f, stderr=subprocess.STDOUT, cwd=folder, timeout=100)
    log = (folder/"run.log").read_text(encoding="utf-8", errors="replace")
    assert "Quick loaded" in log and "engine=recompiled" in log
    after = log.split("Quick loaded")[-1]
    rows = [tuple(map(int, row)) for row in re.findall(r"\[I shadow_pass\]\s+\d+ (\d+) (\d+) (\d+)", after)]
    assert len(rows) >= 20, (name, len(rows))
    print(name, len(rows), sorted(set(rows)), flush=True)
    assert all(r[:2] == expected for r in rows[-20:]), name
    if not expected[1]:
        assert not any(r[2] for r in rows[-20:]), name
    assert (folder/"test.state").read_bytes() == data
for a, b in (("plain", "maps"), ("pt_off", "pt_maps"), ("pt_maps", "pt_traced")):
    assert (args.out/a/"frame.png").read_bytes() != (args.out/b/"frame.png").read_bytes(), (a, b)

if args.menus:
    for language in ("ru", "en", "de", "fr", "it", "es"):
        folder = args.out/language
        folder.mkdir()
        with (folder/"menu.log").open("xb") as f:
            subprocess.run(base + ["--loc", language, "--path-tracing", "--launcher-page", "settings",
                            "--launcher-keys", ",".join(["Down"]*15), "--launcher-shot", "menu.png"],
                           check=True, cwd=folder, stdout=f, stderr=subprocess.STDOUT, timeout=30)
        assert (folder/"menu.png").is_file()
        print(language, "settings captured", flush=True)
