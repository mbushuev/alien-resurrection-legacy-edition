"""Local build driver for the Windows setup. Never run this from an installed game."""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile
import urllib.request

from generate_local import generate
from extract_iso import Disc
from transaction import EXE, install, rollback, recover, lock, safe_path, sha, read_json
import movie_setup

ROOT = Path(__file__).resolve().parents[1]
KIT = ROOT / "kit"
CC = "w64devkit-x64-2.8.0.7z.exe"
CC_URL = "https://github.com/skeeto/w64devkit/releases/download/v2.8.0/" + CC
CC_HASH = "6252bf34fe2231a55ac7f03d482b36d2c7c58697990551bba508102cfb3f342e"
# Raw USA Track 1. Read only the two bounded executable extents. Hash the
# exact bytes passed to the generator, not the CUE, filenames or user path.
PROGRAMS = {
    "ALIEN.BIN": (58, 626688, "16e65044d405e28842ef8b4ebe2741fc3880d38ecc8ddae7ecf79dc3533717c2"),
    "SLUS_006.33": (24, 69632, "527ea6c739ad9fdb0eee554405d88e79d8a05ae24f748ad3106c55fa771efb23"),
}
FLAGS = ["-D__USE_MINGW_ANSI_STDIO=1", "-Isrc/runtime", "-O3", "-DNDEBUG",
         "-std=gnu11", "-O2", "-fno-strict-aliasing", "-Wno-unused-label",
         "-Wno-unused-variable", "-Wno-unused-but-set-variable"]
LIBS = ["-lm", "-lkernel32", "-luser32", "-lgdi32", "-lwinspool", "-lshell32",
        "-lole32", "-loleaut32", "-luuid", "-lcomdlg32", "-ladvapi32"]


def status(percent, text):
    print(f"@{percent} {text}", flush=True)


def track_path(path):
    if path.suffix.lower() == ".cue":
        with path.open("rb") as f:
            data = f.read(65536)
        try:
            cue = data.decode("utf-8-sig")
        except UnicodeDecodeError:
            cue = data.decode("mbcs" if os.name == "nt" else "latin-1")
        match = re.search(r'(?im)^\s*FILE\s+(?:"([^"]+)"|(\S+))\s+BINARY\s+TRACK\s+0?1\s+MODE2/2352\b', cue)
        if not match:
            raise ValueError("Expected CUE with Track 01 MODE2/2352")
        name = Path(match[1] or match[2])
        if name.anchor or ".." in name.parts:
            raise ValueError("Select the Track 1 BIN directly")
        path = path.parent / name
    return path


def read_disc(path):
    d = Disc(track_path(path))
    try:
        if d.data(16)[1:6] != b"CD001":
            raise ValueError("Expected raw BIN, USA SLUS-00633 (MODE2/2352)")
        programs = {}
        for name, (lba, size, digest) in PROGRAMS.items():
            src = b"".join(d.data(lba+i) for i in range((size+2047)//2048))[:size]
            if hashlib.sha256(src).hexdigest() != digest:
                raise ValueError(f"{name}: expected unmodified USA SLUS-00633 Track 1")
            programs[name] = src
        return programs
    finally:
        d.f.close()


def run(argv, env=None):
    command = [str(x) for x in argv]
    p = subprocess.run(command, cwd=ROOT, env=env, stdin=subprocess.DEVNULL,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if p.returncode:
        raise RuntimeError(f"{Path(command[0]).name} ({p.returncode}): " +
                           p.stdout[-1800:].decode("utf-8", "replace"))


def compiler(options, target, scratch):
    archive = ROOT / CC
    cache = safe_path(target, ".reborn/" + CC)
    if options.compiler:
        shutil.copyfile(options.compiler, archive)
    elif cache.is_file() and sha(cache) == CC_HASH:
        shutil.copyfile(cache, archive)
    elif options.download:
        status(8, "Downloading w64devkit 2.8.0")
        with urllib.request.urlopen(CC_URL, timeout=60) as response, archive.open("xb") as f:
            while chunk := response.read(1024 * 1024):
                if f.tell() + len(chunk) > 64000000:
                    raise ValueError("Unexpected compiler size")
                f.write(chunk)
    else:
        raise ValueError("Offline setup requires " + CC)
    if sha(archive) != CC_HASH:
        raise ValueError("w64devkit SHA-256 mismatch")
    status(14, "Extracting verified GCC 16.1.0")
    run([archive, "-y", "-o" + scratch.name])
    tools = scratch / "w64devkit/bin"
    if not (tools / "gcc.exe").is_file():
        raise ValueError("Compiler not found")
    env = {k: os.environ[k] for k in ("SystemRoot", "WINDIR", "COMSPEC") if k in os.environ}
    env.update(PATH=str(tools) + os.pathsep + os.path.join(os.environ["SystemRoot"], "System32"),
               TEMP=str(ROOT), TMP=str(ROOT))
    return tools, env


def compile_game(programs, tools, env):
    status(20, "Translating SLUS and ALIEN")
    gen = ROOT / "gen"
    gen.mkdir()
    generate(programs, gen)
    sources = sorted(gen.glob("*/*.c"))
    if not sources or not all((gen / p / (p + "_table.c")).is_file() for p in ("alien", "slus")):
        raise RuntimeError("Missing game dispatch tables")

    def build(src):
        run([tools / "gcc.exe", *FLAGS, "-o", src.name+".obj", "-c", src.relative_to(ROOT)], env)

    jobs = min(7, max(1, (os.cpu_count() or 2) - 1))
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        futures = [pool.submit(build, s) for s in sources]
        for i, future in enumerate(concurrent.futures.as_completed(futures), 1):
            future.result()
            status(28 + i * 54 // len(sources), f"GCC  {i}/{len(sources)}")
    run([tools / "ar.exe", "rcsD", "game_code.a", *(s.name+".obj" for s in sources)], env)


def link(tools, env):
    status(86, "Linking Reborn")
    # Absolute import-lib path sorts SDL before the toolchain DLLs,
    # matching the normal CMake build's import addresses. Strip in ld:
    # running strip separately rewrites the COFF timestamp and checksum,
    # consuming a rollback point on an otherwise identical reinstall.
    objects = sorted(KIT.glob("*.obj"))
    run([tools / "g++.exe", "-O3", "-DNDEBUG", "-mwindows", "-static", "-s", "-Wl,--stack,16777216,--no-insert-timestamp",
         *(p.relative_to(ROOT) for p in objects), "-o", EXE, "game_code.a",
         "kit/libimgui.a", KIT / "libSDL3.dll.a", *LIBS], env)
    if (ROOT / EXE).stat().st_size < 1024 * 1024:
        raise RuntimeError("Unexpected executable size")


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--target", required=True, type=Path)
    parser.add_argument("--disc", type=Path)
    parser.add_argument("--compiler", type=Path)
    parser.add_argument("--media", type=Path)
    parser.add_argument("--download", action="store_true")
    parser.add_argument("--smooth-movies", action="store_true")
    parser.add_argument("--ffmpeg-zip", type=Path)
    parser.add_argument("--rollback", action="store_true")
    parser.add_argument("--rebuild", action="store_true")
    opts = parser.parse_args()
    target = opts.target.absolute()
    meta = read_json(ROOT / "build.json")
    files = {f: ROOT / "base" / f for f in meta["base"]}
    allowed = set(files) | set(meta["media"]) | movie_setup.MANAGED | {EXE, ".reborn/install.json", ".reborn/disc.txt",
                                                ".reborn/game_code.a", ".reborn/" + CC}
    status(1, "Checking installation")
    with lock(target):
        recovered = recover(target, allowed)
        if opts.rollback:
            if not recovered:
                rollback(target, allowed)
            status(100, "Restored")
            return
        game = safe_path(target, EXE)
        if game.exists():
            # A running Windows game maps this image read-only.
            with game.open("r+b"):
                pass
        manifest = safe_path(target, ".reborn/install.json")
        prev = read_json(manifest) if manifest.is_file() else {}
        if prev and prev.get("format") != 1:
            raise ValueError("This installation requires a newer installer")
        disc = opts.disc or (Path(prev["disc"]) if prev else None)
        if not disc:
            raise ValueError("Select the original USA CUE or Track 1 BIN")
        status(4, "Checking USA SLUS-00633")
        programs = read_disc(disc)
        status(6, "Checking HD interface and translations")
        for name, digest in meta["media"].items():
            src = safe_path(ROOT / "base", name)
            if sha(src) != digest:
                raise ValueError(f"Damaged bundled media: {name}")
            files[name] = src
        # Older command lines can still supply explicit overrides. Missing
        # entries always come from the complete package, even on first run.
        if opts.media:
            imported = False
            for name in meta["media"]:
                src = safe_path(opts.media.absolute(), name)
                if not src.is_file():
                    continue
                imported = True
                if name.startswith("localization/locales/"):
                    data = json.loads(src.read_text(encoding="utf-8-sig"))
                    data["host_ui"] = read_json(files["localization/host_ui/" + src.name])["host_ui"]
                    src = ROOT / src.name
                    src.write_text(json.dumps(data, ensure_ascii=False, indent=2)+"\n", encoding="utf-8")
                files[name] = src
            if not imported:
                raise ValueError("No Reborn media files in this folder")
        # CPython supports the deep paths in GCC's C++ headers even on
        # .NET Framework hosts with the legacy 260 character limit.
        with tempfile.TemporaryDirectory(prefix="tool-", dir=ROOT) as temp:
            tools, env = compiler(opts, target, Path(temp))
            key = hashlib.sha256(json.dumps([meta["inputs"], PROGRAMS, CC_HASH, FLAGS],
                                            sort_keys=True).encode()).hexdigest()
            archive = ROOT / "game_code.a"
            cache = safe_path(target, ".reborn/game_code.a")
            if (not opts.rebuild and prev.get("key") == key and cache.is_file()
                    and sha(cache) == prev.get("objects")):
                shutil.copyfile(cache, archive)
                if sha(archive) != prev["objects"]:
                    raise RuntimeError("Cache changed during update")
                status(80, "Reusing verified local objects")
            else:
                compile_game(programs, tools, env)
            link(tools, env)
        hint = ROOT / "disc.txt"
        hint.write_text(str(disc.absolute()), encoding="utf-8")
        files.update({EXE: ROOT / EXE, ".reborn/disc.txt": hint, ".reborn/game_code.a": archive, ".reborn/" + CC: ROOT / CC})
        movies = movie_setup.stage(opts, track_path(disc), ROOT, target, files, prev,
                                   lambda pct, en, ru: status(pct, en))
        status(97, "Backing up and installing")
        install(target, files, dict(format=1, build=meta["version"], disc=str(disc.absolute()),
                                    key=key, objects=sha(archive), exe=sha(ROOT / EXE), **movies), allowed)
        status(100, "Installed " + meta["version"])


if __name__ == "__main__":
    try:
        main()
    except Exception as error:
        print("ERROR: " + str(error), flush=True)
        sys.exit(1)
