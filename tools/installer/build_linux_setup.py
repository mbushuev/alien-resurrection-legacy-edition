"""Package an offline x86_64 Linux AppImage. Inputs never include a game disc."""
import argparse
import os
import json
from pathlib import Path
import re
import shutil
import subprocess
import tempfile

from build_setup import ROOT, GENERATOR
from media_pack import reviewed_media
from transaction import sha
from linux_install import TARGET

ZIG_HASH = "24aeeec8af16c381934a6cd7d95c807a8cb2cf7df9fa40d359aa884195c4716c"
RUNTIME_HASH = "617aa77314d57c8b8e4fae9c3f0b35af7b30d5529cb69e98f64f92510ed98a46"
SDL_HASH = "092782730a15259956945c17860aef935c9450f9a6366fa3f0ecd4fa3e08a7e0"
ICONV_HASH = "59b942b8a9dfabcfec7d65ff2be1de2e59902765837768ca37468cef5dca9571"


def check(path, expected):
    if sha(path) != expected:
        raise ValueError(f"Unexpected SHA-256: {path}")


def host_build(out, sdk, zig, jobs):
    # Keep the same CMake source list as the Windows and ordinary builds.
    host = out / "host"
    env = dict(os.environ, ZIG_GLOBAL_CACHE_DIR=str(out/"global"),
               ZIG_LOCAL_CACHE_DIR=str(out/"local"), REBORN_ZIG=str(zig/"zig"))
    flags = []
    for mode, name in [("cc", "C_COMPILER"), ("c++", "CXX_COMPILER"),
                       ("ar", "AR"), ("ranlib", "RANLIB")]:
        wrapper = out / ("zig-" + mode)
        target = f" -target {TARGET}" if mode in ("cc", "c++") else ""
        wrapper.write_text(f'#!/bin/sh\nexec "$REBORN_ZIG" {mode}{target} "$@"\n')
        wrapper.chmod(0o755)
        flags.append(f"-DCMAKE_{name}={wrapper}")
    subprocess.run(["cmake", "-S", ROOT, "-B", host, "-G", "Ninja", *flags,
                    "-DCMAKE_BUILD_TYPE=Release", "-DGAME_CODE=installer",
                    f"-DCMAKE_PREFIX_PATH={sdk}"], check=True, env=env)
    subprocess.run(["cmake", "--build", host, "--parallel", str(jobs)], check=True, env=env)
    return host


def copy(source, dest):
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copyfile(source, dest)


def package(app, host, sdk, zig, args):
    version = (host/"identity.h").read_text()
    revision = re.search(r'#define ARLE_COMMIT "(.*?)"', version)[1]
    build = re.search(r'#define PORT_VERSION "(.*?)"', version)[1] + " (" + revision + ")"
    objects = [Path(p).resolve(strict=True) for p in (host/"host-objects.txt").read_text().splitlines()]
    names = {p.name for p in objects}
    if (len(objects) != len(names) or not {"cpu.c.o", "overrides_table.c.o"} <= names
            or any(not obj.is_relative_to(host/"CMakeFiles/AlienResurrectionReborn.dir")
                   or re.match(r"(?i)(alien_|slus_|nogen\.)", obj.name) for obj in objects)):
        raise ValueError("Unexpected Linux host object list")
    symbols = subprocess.check_output(["nm", "-g", "--defined-only", *objects], text=True)
    if re.search(r"(?im) [a-z] (alien|slus)_(func_|resume_|dispatch|lookup|register|table)\w*\s*$", symbols):
        raise ValueError("Unexpected translated game program in host")
    for pos, obj in enumerate(objects):
        copy(obj, app/f"kit/{pos:03d}.o")
    copy(host/"libimgui.a", app/"kit/libimgui.a")
    for name in GENERATOR:
        copy(ROOT/name, app/name)
    copy(ROOT/"tools/prepare_fmv.py", app/"tools/prepare_fmv.py")
    for name in ("install.py", "linux_install.py", "linux_ui.py", "transaction.py", "movie_setup.py"):
        copy(ROOT/"tools/installer"/name, app/"tools"/name)

    files = {
        "lib/libSDL3.so.0": sdk/"lib/libSDL3.so.0",
        "lib/libiconv.so.2": sdk/"lib/libiconv.so.2",
        "licenses/SDL3.txt": args.sdl_license,
        "licenses/libiconv.txt": args.iconv_license,
        "licenses/imgui.txt": ROOT/"third_party/imgui/LICENSE.txt",
        "licenses/Zig.txt": zig/"LICENSE",
        "licenses/libcxx.txt": zig/"lib/libcxx/LICENSE.TXT",
        "licenses/libcxxabi.txt": zig/"lib/libcxxabi/LICENSE.TXT",
        "licenses/libunwind.txt": zig/"lib/libunwind/LICENSE.TXT",
        "LICENSE.txt": ROOT/"LICENSE", "CREDITS.md": ROOT/"CREDITS.md",
        "README.txt": ROOT/"packaging/linux/LOCAL.txt",
        "REBORN_MEDIA.md": ROOT/"docs/REBORN_MEDIA.md",
        "AlienResurrectionReborn.png": ROOT/"packaging/icon/icon_1024.png",
    }
    # Keep the optional layer and its relative manifest together. They
    # are ordinary versioned files owned by the installer transaction.
    if "REBORN_RQ_BUILT:INTERNAL=ON" in (host / "CMakeCache.txt").read_text(encoding="utf-8"):
        files["rt/rq.json"] = host / "rt/rq.json"
        files["rt/rq.so"] = host / "rt/rq.so"
    for name in ("main_menu_logo.png", "menu_band.png", "launcher_art.png", "CREDITS.txt", "replacements.ini"):
        files["textures/"+name] = ROOT/"assets/textures"/name
    for lang in ("en", "ru", "fr", "it", "es", "de"):
        name = f"localization/host_ui/{lang}.json"
        files[name] = ROOT/"assets"/name
    for k, src in files.items():
        copy(src, app/"base"/k)
    media = reviewed_media(args.media_source)
    for k, data in media.items():
        p = app/"base"/k
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_bytes(data)
    kit = {p.relative_to(app).as_posix(): sha(p) for p in (app/"kit").iterdir()}
    receipts = {k: sha(app/"base"/k) for k in sorted(set(files) | set(media))}
    release = dict(version=build, compiler=ZIG_HASH, link=sha(app/"tools/linux_install.py"),
                   inputs={k: sha(app/k) for k in GENERATOR}, kit=kit, files=receipts)
    (app/"build.json").write_text(json.dumps(release, sort_keys=True, indent=2))
    copy(ROOT/"packaging/icon/icon_1024.png", app/"reborn.png")
    (app/"reborn.desktop").write_text("[Desktop Entry]\nType=Application\nName=Reborn Setup\n"
                                      "Exec=AppRun\nIcon=reborn\nCategories=Game;\n")
    (app/"AppRun").write_text('#!/bin/sh\nset -eu\nhere=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)\n'
                              'exec python3 -IB "$here/tools/linux_install.py" "$@"\n')
    (app/"AppRun").chmod(0o755)
    print(build, len(objects), "Linux host objects,", len(media), "bundled presentation files")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for opt in ("out", "sdk", "media-source", "zig", "runtime", "sdl-license", "iconv-license"):
        parser.add_argument("--"+opt, type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=5)
    args = parser.parse_args()
    out, sdk = args.out.resolve(), args.sdk.resolve()
    out.mkdir(parents=True, exist_ok=True)
    check(args.runtime, RUNTIME_HASH)
    check(args.zig, ZIG_HASH)
    check(sdk/"lib/libSDL3.so.0", SDL_HASH)
    check(sdk/"lib/libiconv.so.2", ICONV_HASH)
    with tempfile.TemporaryDirectory(dir=out) as scratch:
        app = Path(scratch)
        subprocess.run(["tar", "-xf", args.zig, "-C", app], check=True)
        zig = app/"zig"
        (app/"zig-x86_64-linux-0.14.1").rename(zig)
        host = host_build(out, sdk, zig, args.jobs)
        package(app, host, sdk, zig, args)
        image = out/"RebornSetup-x86_64.AppImage"
        with tempfile.TemporaryDirectory(dir=out) as stage:
            new = Path(stage)/image.name
            subprocess.run(["mksquashfs", app, new, "-noappend", "-all-root", "-no-progress",
                            "-comp", "zstd", "-Xcompression-level", "12", "-b", "256K",
                            "-offset", str(args.runtime.stat().st_size)], check=True)
            with new.open("r+b") as f:
                f.write(args.runtime.read_bytes())
            new.chmod(0o755)
            new.replace(image)
        print(sha(image), image)


if __name__ == "__main__":
    main()
