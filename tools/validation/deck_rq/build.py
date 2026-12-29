#!/usr/bin/env python3
"""Build a private comparison host using the 1647479 Linux kit. Never install a layer."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]


def run(*argv, **kwargs):
    subprocess.run(argv, check=True, **kwargs)


def build():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("game", "sdk", "appdir", "out"):
        parser.add_argument("--" + key, required=True, type=lambda s: Path(s).resolve())
    parser.add_argument("--rq", action="store_true", help="include the optional Vulkan Ray Query module")
    parser.add_argument("--game-code", type=Path,
                        help="Use a matching locally compiled game_code.a from a private test build")
    args = parser.parse_args()
    kit = args.appdir / "kit"
    game = args.game
    archive = args.game_code.resolve() if args.game_code else game / ".reborn/game_code.a"
    if not archive.is_file():
        parser.error("Missing local game code archive")
    exe = args.out / "AlienResurrectionReborn"
    if args.out.is_relative_to(game) or args.out.is_relative_to(args.appdir):
        parser.error("Use a new private output directory outside both installations")
    objects = sorted(kit.glob("*.o"))
    units = {"014": "runtime/pgxp.c", "027": "render/gpu_hw.c", "034": "render/texcache.c",
             "035": "platform/main.c"}
    units["029"] = "render/section_scene.c"
    units["038"] = "platform/settings.c"
    units["040"] = "platform/launcher.cpp"
    for unit, name in (("014", "pgxp_alu"), ("027", "render_init"),
                       ("029", "dynamic_scene"), ("034", "texcache_spare"), ("035", "main"), ("038", "input_pad_held"),
                       ("040", "launcher_run")):
        symbols = subprocess.check_output(["nm", kit / (unit + ".o")], text=True)
        if not any(row.endswith(" T " + name) for row in symbols.splitlines()):
            parser.error("Unexpected kit layout. Use the 1647479 AppImage.")
    args.out.mkdir(mode=0o700)
    work = args.out / "build"
    work.mkdir()
    for folder in ("render", "hw", "runtime", "platform"):
        shutil.copytree(ROOT / "src" / folder, work / "src" / folder)
    os.chdir(work)
    shutil.copytree(ROOT / "third_party/imgui", work / "third_party/imgui")
    identity = Path("src/platform/identity.h.in").read_text()
    for key, value in {"ARLE_TITLE": "Alien Resurrection: Reborn", "PROJECT_NAME": exe.name,
                       "ARLE_VERSION": (ROOT / "VERSION").read_text().strip(),
                       "ARLE_COMMIT": "Deck-RQ-test" if args.rq else "Deck-SW-test"}.items():
        identity = identity.replace("@" + key + "@", value)
    Path("identity.h").write_text(identity)
    zig = args.appdir / "zig" / "zig"
    os.environ["ZIG_LIB_DIR"] = str(zig.parent / "lib")
    os.environ["HOME"] = str(work)
    os.environ.setdefault("ZIG_GLOBAL_CACHE_DIR", str(work / "cache"))
    os.environ.setdefault("ZIG_LOCAL_CACHE_DIR", str(work / "cache-local"))
    target = ["-target", "x86_64-linux-gnu.2.31"]
    cc = [zig, "cc", *target, "-I.", "-Isrc/runtime", "-Isrc/hw", "-I" + str(args.sdk)]
    if args.rq:
        rt = args.out / "rt"
        rt.mkdir()
        run(*cc, "-O2", "-fPIC", "-shared", "src/render/vulkan/rq_layer.c", "-o", rt / "rq.so")
        shutil.copyfile("src/render/vulkan/linux.json", rt / "rq.json")
    run(*cc, "-O2", "-UNDEBUG", HERE.parent / "test_pgxp.c", "src/runtime/pgxp.c", "-o", "test_pgxp")
    run("./test_pgxp")
    run(*cc, "-O2", "-UNDEBUG", "-Isrc/render", HERE.parent / "test_texcache.c", "src/render/texcache.c",
        "-o", "test_texcache")
    run("./test_texcache")
    for number, name in units.items():
        compiler = [zig, "c++", *cc[2:], "-std=c++17", "-Ithird_party/imgui"] if name.endswith(".cpp") else cc
        run(*compiler, "-O3", "-DNDEBUG", "-fno-strict-aliasing", "-c", "src/" + name, "-o", number + ".o")
    run(zig, "c++", *target, "-O2", "-s", "-o", exe,
        *(p for p in objects if p.stem not in units), *(n + ".o" for n in units),
        archive, kit / "libimgui.a", game / "lib/libSDL3.so.0",
        "-Wl,-rpath,$ORIGIN/lib", "-lm", "-ldl", "-lpthread")
    for folder in ("lib", "localization", "textures", "ui_design"):
        shutil.copytree(game / folder, args.out / folder)
    shutil.copytree(ROOT / "assets/localization/host_ui", args.out / "localization/host_ui", dirs_exist_ok=True)
    print("Private test only", exe)


if __name__ == "__main__":
    build()
