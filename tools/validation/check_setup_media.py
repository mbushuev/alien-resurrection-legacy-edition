"""Verify the Windows payload or installed Linux assets and a six-language Vulkan run."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import sys
from zipfile import ZipFile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "installer"))
from media_pack import MEDIA, reviewed_media


def check(package, game):
    expected = reviewed_media(game)
    if package is None:
        for name, payload in expected.items():
            if (game/name).read_bytes() != payload:
                raise ValueError(f"Different installed data: {name}")
        print(f"Verified {len(expected)} installed assets")
        return
    with ZipFile(package) as archive:
        manifest = json.loads(archive.read("build.json"))
        if set(manifest["media"]) != set(MEDIA):
            raise ValueError("Missing or unexpected presentation files")
        for name in MEDIA:
            data = archive.read("base/" + name)
            if data != expected[name] or data != (game / name).read_bytes():
                raise ValueError(f"Media mismatch: {name}")
            if hashlib.sha256(data).hexdigest() != manifest["media"][name]:
                raise ValueError(f"Digest mismatch: {name}")
    print(f"Verified {len(expected)} bundled and installed assets")


def smoke(game, state, out):
    out.mkdir()
    data = state.read_bytes()
    marker = data.rfind(b"HOST")
    if marker < 0:
        raise ValueError("Expected USA gameplay state")
    frame = struct.unpack_from("<q", data, marker+4)[0]
    for lang in ("en", "ru", "de", "fr", "it", "es"):
        dest = out / lang
        dest.mkdir()
        shutil.copyfile(state, dest / "test.state")
        cmd = [game / ("AlienResurrectionReborn.exe" if sys.platform == "win32" else "AlienResurrectionReborn"), "--headless", "--save-dir", ".",
               "--profile", "reborn", "--renderer", "hw", "--gpu-driver", "vulkan",
               "--skip-intro", "--loc", lang, "--load-state", "800:test.state",
               "--frames", str(frame + 84), "--trace-hud-layout",
               "--press", f"{frame + 48}:weapon_wheel:32",
               "--shot", f"{frame + 36}:hud.png", "--shot", f"{frame + 72}:wheel.png"]
        if sys.platform == "linux":
            cmd.extend(["--scale", "2", "--audio-mode", "2", "--path-tracing"])
        with (dest / "run.log").open("xb") as log:
            subprocess.run(cmd, cwd=dest, stdout=log, stderr=subprocess.STDOUT, check=True, timeout=100)
        report = (dest / "run.log").read_text(encoding="utf-8", errors="replace")
        verify_run(report, dest, game, lang)
        print(lang, "local assets, fonts, HUD, weapon wheel and save load OK", flush=True)


def verify_run(report, dest, game, lang):
    for key in (f"loaded locale '{lang}'", "loaded HiDPI icon atlas", "loaded slim tracker",
                "loaded industrial HUD", "loaded industrial radial wheel",
                "loaded 2K weapon blueprint atlas", "Quick loaded", "[I panel] vitals", "[I ammo ]"):
        if key not in report:
            raise RuntimeError(f"{lang}: expected {key}")
    if (report.count("baked font ") < 3 or not all((dest / p).is_file() for p in ("hud.png", "wheel.png"))
            or not any(Path(line.split("root=", 1)[1]).resolve() == game
                       for line in report.splitlines() if "loaded locale " in line and "root=" in line)):
        raise RuntimeError(f"{lang}: check fonts, installed asset root and capture")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("payload", type=Path, nargs="?", help="Windows payload.zip, omit for Linux")
    parser.add_argument("folder", type=Path)
    parser.add_argument("--state", type=Path, help="Live USA save with an equipped weapon and HUD visible")
    parser.add_argument("--out", type=Path)
    args = parser.parse_args()
    if bool(args.state) != bool(args.out):
        parser.error("Use --state and --out together")
    check(args.payload, args.folder.resolve())
    if args.state:
        smoke(args.folder.resolve(), args.state, args.out)
