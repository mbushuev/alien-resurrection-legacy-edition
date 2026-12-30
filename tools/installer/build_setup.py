"""Build the Windows local-link setup from an object-only CMake tree."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import urllib.request
from zipfile import ZipFile, ZIP_DEFLATED

from media_pack import reviewed_media

ROOT = Path(__file__).resolve().parents[2]

PYTHON = "https://www.python.org/ftp/python/3.14.11/python-3.14.11-embed-amd64.zip"
PY_HASH = "52b9775fe08eb7344068fb2ea161482cd78fdccbbe921603271cd60aaaec5964"
GENERATOR = [
    "tools/generate_local.py", "tools/recomp.py", "tools/extract_iso.py", "tools/analyze.py",
    "tools/psx/__init__.py", "tools/psx/mips.py", "tools/psx/exe.py",
    "tools/overrides_alien.txt", "tools/overrides_slus.txt",
    "src/runtime/recomp.h", "src/runtime/pgxp.h", "src/runtime/pgxp_inline.h",
    "src/runtime/legacy_sites.inc",
]


def build(host, sdk, python, payload, media):
    if not python.is_file():
        with urllib.request.urlopen(PYTHON, timeout=60) as response:
            data = response.read(16000000)
        if hashlib.sha256(data).hexdigest() != PY_HASH:
            raise ValueError("Unexpected embedded Python download")
        python.write_bytes(data)
    if hashlib.sha256(python.read_bytes()).hexdigest() != PY_HASH:
        raise ValueError("Wrong embedded Python SHA-256")
    cache = (host / "CMakeCache.txt").read_text(encoding="utf-8")
    if "GAME_CODE:STRING=installer\n" not in cache or "CMAKE_BUILD_TYPE:STRING=Release\n" not in cache:
        raise ValueError("Use an explicit Release installer tree")
    identity = (host / "identity.h").read_text(encoding="utf-8")
    version = re.search(r'#define PORT_VERSION "(.*?)"', identity)[1]
    revision = re.search(r'#define ARLE_COMMIT "(.*?)"', identity)[1]
    objects = [Path(p).resolve(strict=True) for p in (host / "host-objects.txt").read_text(encoding="utf-8").splitlines()]
    names = [obj.name for obj in objects]
    if (len(names) != len(set(names)) or "cpu.c.obj" not in names or "overrides_table.c.obj" not in names
            or any(not obj.is_relative_to(host / "CMakeFiles/AlienResurrectionReborn.dir")
                   or re.match(r"(?i)(alien_|slus_|nogen\.)", obj.name) for obj in objects)):
        raise ValueError("Unexpected host object list")
    # Require references to the dispatch tables, never their definitions.
    symbols = subprocess.check_output(["nm", "-g", "--defined-only", *(str(x) for x in objects)],
                                      encoding="utf-8", errors="replace")
    if re.search(r"(?im) [a-z] (alien|slus)_(func_|resume_|dispatch|lookup|register|table)\w*\s*$", symbols):
        raise ValueError("Unexpected translated game program in host")
    base = {
        "SDL3.dll": sdk / "bin/SDL3.dll",
        "licenses/SDL3.txt": sdk / "share/licenses/SDL3/LICENSE.txt",
        "licenses/imgui.txt": ROOT / "third_party/imgui/LICENSE.txt",
        "LICENSE.txt": ROOT / "LICENSE", "CREDITS.md": ROOT / "CREDITS.md",
        "README.txt": ROOT / "packaging/windows/LOCAL.txt",
        "REBORN_MEDIA.md": ROOT / "docs/REBORN_MEDIA.md",
    }
    # Keep the optional layer and its relative manifest together. They
    # are ordinary versioned files owned by the installer transaction.
    if "REBORN_RQ_BUILT:INTERNAL=ON" in (host / "CMakeCache.txt").read_text(encoding="utf-8"):
        base["rt/rq.json"] = host / "rt/rq.json"
        base["rt/rq.dll"] = host / "rt/rq.dll"
    for name in ("main_menu_logo.png", "menu_band.png", "launcher_art.png", "CREDITS.txt", "replacements.ini"):
        base["textures/"+name] = ROOT / "assets/textures" / name
    for lang in ("en", "ru", "fr", "it", "es", "de"):
        name = f"localization/host_ui/{lang}.json"
        base[name] = ROOT / "assets" / name
    inputs = {k: hashlib.sha256((ROOT / k).read_bytes()).hexdigest() for k in GENERATOR}
    meta = dict(version=version + " (" + revision + ")", base=list(base),
                media={k: hashlib.sha256(data).hexdigest() for k, data in media.items()}, inputs=inputs)
    with ZipFile(payload, "w", compression=ZIP_DEFLATED, compresslevel=6) as z:
        with ZipFile(python) as embed:
            for name in embed.namelist():
                data = embed.read(name)
                if name.endswith("._pth"):
                    data += b"\r\n../tools\r\n"
                z.writestr("py/"+name, data)
        z.write(ROOT/"tools/prepare_fmv.py", "tools/prepare_fmv.py")
        for k in GENERATOR+["tools/install.py", "tools/transaction.py", "tools/movie_setup.py"]:
            local = ROOT / ("tools/installer/" + Path(k).name if k not in GENERATOR else k)
            z.write(local, k)
        for i, obj in enumerate(objects):
            z.write(obj, f"kit/{i:03d}.obj")
        z.write(host / "libimgui.a", "kit/libimgui.a")
        z.write(sdk / "lib/libSDL3.dll.a", "kit/libSDL3.dll.a")
        for k, p in base.items():
            z.write(p, "base/"+k)
        for name, data in media.items():
            z.writestr("base/"+name, data)
        z.writestr("build.json", json.dumps(meta, sort_keys=True))
    print(meta["version"], len(objects), "host objects,", len(media), "bundled presentation files")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sdk", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--media-source", type=Path, required=True,
                        help="Folder containing the reviewed localization and ui_design directories")
    parser.add_argument("--python-zip", type=Path)
    parser.add_argument("--jobs", default="6")
    args = parser.parse_args()
    media = reviewed_media(args.media_source)
    out, sdk = args.out.resolve(), args.sdk.resolve()
    out.mkdir(exist_ok=True, parents=True)
    host = out / "host"
    subprocess.run(["cmake", "-S", ROOT, "-B", host, "-G", "Ninja", "-DCMAKE_BUILD_TYPE=Release",
                    "-DGAME_CODE=installer", "-DCMAKE_C_COMPILER=gcc", "-DCMAKE_CXX_COMPILER=g++",
                    f"-DCMAKE_PREFIX_PATH={sdk}"], check=True)
    subprocess.run(["cmake", "--build", host, "--parallel", args.jobs], check=True)
    payload = out / "payload.zip"
    build(host, sdk, args.python_zip or out/"python.zip", payload, media)
    csc = Path(os.environ["WINDIR"]) / "Microsoft.NET/Framework64/v4.0.30319/csc.exe"
    setup = out / "RebornSetup.exe"
    subprocess.run([csc, "/nologo", "/target:winexe", "/platform:x64", "/optimize+", "/codepage:65001",
                    "/r:System.IO.Compression.dll", "/r:System.IO.Compression.FileSystem.dll",
                    "/win32icon:" + str(ROOT/"packaging/icon/AppIcon.ico"), "/out:" + str(setup),
                    "/resource:" + str(payload) + ",payload", ROOT/"tools/installer/Setup.cs"], check=True)
    print(setup)


if __name__ == "__main__":
    main()
