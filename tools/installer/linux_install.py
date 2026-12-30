"""Offline local link and update driver for the Linux x86_64 AppImage."""
import argparse
import concurrent.futures
import hashlib
import json
import os
from pathlib import Path
import platform
import shutil
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
sys.path.append(str(ROOT / "tools"))
from generate_local import generate
from install import PROGRAMS, read_disc, track_path
import movie_setup
from transaction import EXE, STATE, install, lock, read_json, recover, rollback, safe_path, sha

TARGET = "x86_64-linux-gnu.2.31"
FLAGS = ["-O2", "-DNDEBUG", "-std=gnu11", "-fno-strict-aliasing", "-Wno-unused-label",
         "-Wno-unused-variable", "-Wno-unused-but-set-variable"]
ARCHIVE = ".reborn/game_code.a"
HINT = ".reborn/disc.txt"


def fingerprint(parts):
    return hashlib.sha256(json.dumps(parts, sort_keys=True).encode()).hexdigest()


def build(tmp, programs, target, old, meta, rebuild, report):
    zig = ROOT / "zig/zig"
    env = dict(PATH="/usr/bin:/bin", HOME=str(tmp), TMPDIR=str(tmp), LC_ALL="C",
               ZIG_GLOBAL_CACHE_DIR=str(tmp/"global"), ZIG_LOCAL_CACHE_DIR=str(tmp/"local"),
               ZIG_LIB_DIR=str(ROOT/"zig/lib"))

    def run(*args):
        p = subprocess.run([zig, *args], cwd=tmp, env=env, stdin=subprocess.DEVNULL,
                           stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        if p.returncode:
            raise RuntimeError(f"Zig {args[0]} ({p.returncode})\n" +
                               p.stdout[-1800:].decode("utf-8", "replace"))

    archive = tmp / "game_code.a"
    cache = safe_path(target, ARCHIVE)
    key = fingerprint([TARGET, FLAGS, PROGRAMS, meta["inputs"], meta["compiler"]])
    if (not rebuild and old.get("key") == key and cache.is_file()
            and sha(cache) == old.get("objects")):
        shutil.copyfile(cache, archive)
        if sha(archive) != old["objects"]:
            raise ValueError("Cache changed during update")
        report(75, "Reusing verified local objects", "Используем проверенный кэш")
    else:
        report(10, "Translating the disc programs", "Рекомпиляция программ с диска")
        gen = tmp / "gen"
        gen.mkdir()
        generate(programs, gen)
        sources = sorted(gen.glob("*/*.c"))
        if not all((gen / k / (k + "_table.c")).is_file() for k in ("alien", "slus")):
            raise RuntimeError("Missing game dispatch tables")

        def compile_one(src):
            run("cc", "-target", TARGET, *FLAGS, "-I", ROOT / "src/runtime",
                "-c", src.relative_to(tmp), "-o", src.name + ".o")

        jobs = max(1, min(5, len(os.sched_getaffinity(0)) - 1))
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
            futures = [pool.submit(compile_one, s) for s in sources]
            for i, done in enumerate(concurrent.futures.as_completed(futures), 1):
                done.result()
                report(15 + i*60//len(sources), f"Clang   {i}/{len(sources)}")
        run("ar", "rcsD", archive, *(s.name + ".o" for s in sources))

    report(78, "Linking the native Linux game", "Компоновка игры для Linux")
    binary = tmp / EXE
    link = fingerprint([key, sha(archive), meta["kit"], meta["version"], meta["link"]])
    previous = safe_path(target, EXE)
    if (not rebuild and old.get("link") == link and previous.is_file()
            and sha(previous) == old.get("exe")):
        shutil.copyfile(previous, binary)
        if sha(binary) != old["exe"]:
            raise ValueError("Executable changed during update")
    else:
        run("c++", "-target", TARGET, "-O2", "-s", "-o", EXE,
            *(ROOT / k for k in sorted(meta["kit"]) if k.endswith(".o")),
            archive, ROOT / "kit/libimgui.a", ROOT / "base/lib/libSDL3.so.0",
            "-Wl,-rpath,$ORIGIN/lib", "-lm", "-ldl", "-lpthread")
    with binary.open("rb") as f:
        if f.read(6) != b"\x7fELF\x02\x01" or binary.stat().st_size < 1024*1024:
            raise ValueError("Unexpected Linux executable")
    binary.chmod(0o755)
    if not os.access(binary, os.X_OK):
        raise ValueError("Choose a Linux directory that allows executable files")
    return key, link, archive, binary


def desktop_entry(target):
    # Exec is parsed twice by desktop environments. Escape reserved
    # characters inside quotes, then escape the string value itself.
    def field(path):
        return str(path).replace("\\", "\\\\").replace("\n", "\\n").replace("\r", "\\r").replace("\t", "\\t")

    exe = str(target / EXE).replace("%", "%%")
    quoted = "".join("\\" + c if c in '\\`"$' else c for c in exe)
    return ("[Desktop Entry]\nType=Application\nName=Alien Resurrection: Reborn\n"
            f'Exec="{field(quoted)}"\nIcon={field(target / (EXE + ".png"))}\n'
            "Terminal=false\nCategories=Game;ActionGame;\n")


def setup(opts, report):
    if sys.platform != "linux" or platform.machine() != "x86_64":
        raise RuntimeError("Requires Linux x86_64")
    target = opts.target.expanduser().absolute()
    meta = read_json(ROOT / "build.json")
    files = {f: ROOT / "base" / f for f in meta["files"]}
    desktop = EXE + ".desktop"
    allowed = set(files) | movie_setup.MANAGED | {EXE, desktop, STATE, ARCHIVE, HINT}
    report(1, "Checking installation", "Проверка установки")
    with lock(target):
        recovered = recover(target, allowed)
        if opts.rollback:
            if not recovered:
                rollback(target, allowed)
            report(100, "Restored", "Версия восстановлена")
            return
        manifest = safe_path(target, STATE)
        old = read_json(manifest) if manifest.is_file() else {}
        if old and (old.get("format") != 1 or old.get("platform") != "linux-x86_64"):
            raise ValueError("Incompatible installation")
        disc = opts.disc or (Path(old["disc"]) if old else None)
        if not disc:
            raise ValueError("Select your USA SLUS-00633 CUE or Track 1 BIN")
        disc = disc.expanduser().absolute()
        programs = read_disc(disc)
        report(4, "Checking HD interface and translations", "Проверка HD-интерфейса и переводов")
        for group, root in (("files", ROOT/"base"), ("kit", ROOT), ("inputs", ROOT)):
            for name, digest in meta[group].items():
                if sha(safe_path(root, name)) != digest:
                    raise ValueError(f"Damaged {group} file: {name}")
        # A private per-attempt directory keeps source, objects and compiler
        # caches off both the immutable AppImage and the user's global cache.
        with tempfile.TemporaryDirectory(dir=target / ".reborn", prefix="build-") as work:
            tmp = Path(work)
            key, link, archive, binary = build(tmp, programs, target, old, meta, opts.rebuild, report)
            hint = tmp / "disc.txt"
            hint.write_text(str(disc), encoding="utf-8")
            shortcut = tmp / desktop
            shortcut.write_text(desktop_entry(target), encoding="utf-8")
            shortcut.chmod(0o755)
            files.update({EXE: binary, HINT: hint, ARCHIVE: archive, desktop: shortcut})
            movies = movie_setup.stage(opts, track_path(disc), tmp, target, files, old, report)
            report(97, "Backing up and installing", "Резервная копия и установка")
            install(target, files, dict(format=1, platform="linux-x86_64", build=meta["version"],
                    disc=str(disc), key=key, link=link, objects=sha(archive), exe=sha(binary), **movies), allowed)
        report(100, "Installed " + meta["version"], "Установлен Reborn " + meta["version"])


def main():
    if len(sys.argv) == 1:
        from linux_ui import wizard
        return wizard(setup)
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--version", action="version", version=read_json(ROOT / "build.json")["version"])
    parser.add_argument("--target", type=Path, required=True)
    parser.add_argument("--disc", type=Path)
    parser.add_argument("--smooth-movies", action="store_true")
    op = parser.add_mutually_exclusive_group()
    op.add_argument("--rollback", action="store_true")
    op.add_argument("--rebuild", action="store_true")
    opts = parser.parse_args()
    setup(opts, lambda pct, text, ru=None: print(f"@{pct} {text}", flush=True))


if __name__ == "__main__":
    try:
        sys.exit(main())
    except Exception as error:
        print("ERROR: " + str(error), file=sys.stderr, flush=True)
        sys.exit(1)
