"""Stage optional local video conversions. No clip or decoder is embedded."""
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import urllib.request
from zipfile import ZipFile

from prepare_fmv import build
from transaction import safe_path, sha

# USA Track 1. Bound reads to the seven reviewed raw extents, including XA.
# No directory traversal or arbitrary media input from a supplied image.
EXTENTS = {
    0: (58157, 1400, "eeffc9404f5ece138040f187d0dfe546c1d08361bf56c4a9afb1db3ab6ac8219"),
    1: (59557, 1128, "e6aaa617b2faa6b865bc1ff603e16ea8b6445ff8e0a06ffb78c57bf798669154"),
    2: (60685, 33600, "92155c2d040e2b48e8111fc02f1a71c94ad6e95ea84c9057546bd792d59a6831"),
    3: (94285, 13816, "5b20efb158e5cf903c0f02d9362cf44c28f376b633c66bc244cf38939127aad3"),
    20: (108101, 1752, "fb666e82881ce78a59be118f809772c176585557676e2bf7e4e8e3d4e7c0f5cd"),
    30: (109853, 1504, "5e6f53d7c6290853ffac713bbab082adcc6dc91993d50be7391260bcead968f5"),
    40: (111357, 3304, "39d8138e262babc6f4820cb7a13c7defab22e641607c3d358724218eb605994e"),
}
NAMES = {i: f"movies/{i}.mkv" for i in EXTENTS}
PLAYER = "tools/ffmpeg.exe"
MANAGED = set(NAMES.values()) | ({PLAYER} if os.name == "nt" else set())
# The three complete local preview sets can be upgraded as a unit. Keep any
# mixed or custom set intact unless a file matches our own install receipt.
PREVIEWS = {
    "126f1cfbe0730eae2fbd2325e2b0126be79f0008fc77ff0a84556c3c541ff5ae",
    "57c34787a3fd9adeff07c851df92d8dc6ee1c01b5829b78e979baaea4d3733fc",
    "cffc6ce84796b6ac357bbccdf5b69221151fb4d9d6b9358eb652086e8ba916f5",
}
RECIPE = "smooth-4x-v1"
WIN_URL = "https://github.com/GyanD/codexffmpeg/releases/download/9.1/ffmpeg-9.1-essentials_build.zip"
ZIP_SHA = "b9bbbb3acece000cbeec994f856649354e52c773807841e78908374b24d658fd"
WIN_SHA = "ed8f66cb877087a96f5bbb40a2944f0e764f2ad8870d5cb647360d912e62bc07"
SHEATH_SHA = "9959487dde724f9b3b997a2353517f43c12e1d96b6225029d0f0453242b4a370"


def decoder(opts, tmp, target, files):
    if os.name != "nt":
        exe = Path("/usr/bin/ffmpeg")
        if not exe.is_file():
            raise ValueError("Smooth movies require /usr/bin/ffmpeg. Retry without conversion.")
        return exe
    # Never execute a tool in a user-selected game directory. Stage a known
    # binary in private scratch and verify the copy before running it.
    existing = safe_path(target, PLAYER)
    exe = tmp / "ffmpeg.exe"
    if existing.is_file():
        shutil.copyfile(existing, exe)
        if sha(exe) not in (WIN_SHA, SHEATH_SHA):
            raise ValueError("Custom tools/ffmpeg.exe detected. Keep it and retry without conversion.")
        return exe
    archive = tmp / "ffmpeg.zip"
    if opts.ffmpeg_zip:
        shutil.copyfile(opts.ffmpeg_zip, archive)
    elif opts.download:
        with urllib.request.urlopen(WIN_URL, timeout=90) as response, archive.open("xb") as output:
            while block := response.read(1024 * 1024):
                if output.tell() + len(block) > 119467219:
                    raise ValueError("Unexpected FFmpeg download size")
                output.write(block)
    else:
        raise ValueError("Provide ffmpeg-9.1-essentials_build.zip or uncheck movie conversion.")
    if sha(archive) != ZIP_SHA:
        raise ValueError("FFmpeg archive SHA-256 mismatch")
    with ZipFile(archive) as bundle, exe.open("xb") as output:
        with bundle.open("ffmpeg-9.1-essentials_build/bin/ffmpeg.exe") as src:
            shutil.copyfileobj(src, output)
    if sha(exe) != WIN_SHA:
        raise ValueError("FFmpeg executable SHA-256 mismatch")
    files[PLAYER] = exe
    return exe


def stage(opts, track, tmp, target, files, previous, report):
    receipt = previous.get("movies", {})
    if not opts.smooth_movies:
        return {"movies": receipt} if receipt else {}

    existing = {}
    for name in NAMES.values():
        path = safe_path(target, name)
        if path.is_file():
            existing[name] = sha(path)
    preview = hashlib.sha256("".join(existing.values()).encode()).hexdigest() in PREVIEWS
    updated = {}
    todo = []
    for i, name in NAMES.items():
        if safe_path(target, f"movies/{i}.mp4").exists():
            continue  # the player always prefers the user's MP4
        if name in existing and not preview:
            if existing[name] != receipt.get("files", {}).get(name):
                continue  # unmanaged or edited
            if receipt.get("recipe") == RECIPE:
                updated[name] = existing[name]
                continue
        todo.append(i)

    if todo or updated:
        report(87, "Checking FFmpeg", "Проверка FFmpeg")
        tool = decoder(opts, tmp, target, files)
    if todo:
        (tmp / "movies").mkdir()
        with track.open("rb") as disc:
            for idx, i in enumerate(todo, 1):
                report(87 + idx, f"Movie {idx}/{len(todo)}", f"Обработка видео {idx}/{len(todo)}")
                start, count, digest = EXTENTS[i]
                src = tmp / f"{i}.STR"
                disc.seek(start * 2352)
                with src.open("xb") as out:
                    out.write(disc.read(count * 2352))
                if sha(src) != digest:
                    raise ValueError(f"Unexpected USA movie {i}.STR. Retry without conversion.")
                try:
                    clip = build(tool, src, tmp, i, smooth=True)
                except subprocess.CalledProcessError as exc:
                    raise RuntimeError(f"FFmpeg failed on {i}.STR. " +
                                       exc.stderr[-600:].decode(errors="replace")) from exc
                src.unlink()
                files[NAMES[i]] = tmp / NAMES[i]
                updated[NAMES[i]] = clip["file_sha256"]
    return {"movies": {"recipe": RECIPE, "files": updated}} if updated else {}
