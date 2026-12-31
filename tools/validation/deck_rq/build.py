#!/usr/bin/env python3
"""Build a private comparison host using the 1647479 Linux kit. Never install a layer."""
import argparse
import concurrent.futures
import os
from pathlib import Path
import shutil
import subprocess
import sys

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[2]


def run(*argv, **kwargs):
    subprocess.run(argv, check=True, **kwargs)


def build():
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("game", "sdk", "appdir", "out"):
        parser.add_argument("--" + key, required=True, type=lambda s: Path(s).resolve())
    parser.add_argument("--cross-zig", type=lambda s: Path(s).resolve(),
                        help="Cross-link only with this Zig compiler. Do not run Linux programs or copy assets.")
    parser.add_argument("--rq", action="store_true", help="include the optional Vulkan Ray Query module")
    parser.add_argument("--manifest", type=lambda s: Path(s).resolve(), required=True,
                        help="Source list and overrides from export.cmake")
    guest = parser.add_mutually_exclusive_group(required=True)
    guest.add_argument("--disc", type=Path, help="Translate a local USA Track 1 BIN or CUE")
    guest.add_argument("--game-code", type=Path,
                        help="Use a matching locally compiled game_code.a from a private test build")
    args = parser.parse_args()
    kit = args.appdir / "kit"
    game = args.game
    archive = args.game_code.resolve() if args.game_code else None
    disc = args.disc.resolve() if args.disc else None
    if archive and not archive.is_file():
        parser.error("Missing local game code archive")
    exe = args.out / "AlienResurrectionReborn"
    if args.out.is_relative_to(game) or args.out.is_relative_to(args.appdir):
        parser.error("Use a new private output directory outside both installations")
    # The numbered kit predates AURIGA and its new USA overrides. Mixing
    # old host objects with current struct definitions can silently change
    # the ABI. Only the unchanged ImGui library comes from the kit.
    units = (args.manifest / "runtime.txt").read_text().splitlines()
    if not units or len(units) != len(set(units)) or any(
        not name.startswith("src/") or ".." in Path(name).parts or
        Path(name).suffix not in (".c", ".cpp") or not (ROOT / name).is_file()
        for name in units
    ):
        parser.error("Invalid runtime.txt. Repeat export.cmake at the source revision.")
    if not (kit / "libimgui.a").is_file():
        parser.error("Missing kit/libimgui.a")
    args.out.mkdir(mode=0o700)
    work = args.out / "build"
    work.mkdir()
    for folder in ("render", "hw", "runtime", "platform", "game"):
        shutil.copytree(ROOT / "src" / folder, work / "src" / folder)
    os.chdir(work)
    shutil.copytree(ROOT / "third_party/imgui", work / "third_party/imgui")
    identity = Path("src/platform/identity.h.in").read_text()
    for key, value in {"ARLE_TITLE": "Alien Resurrection: Reborn", "PROJECT_NAME": exe.name,
                       "ARLE_VERSION": (ROOT / "VERSION").read_text().strip(),
                       "ARLE_COMMIT": "Deck-RQ-test" if args.rq else "Deck-SW-test"}.items():
        identity = identity.replace("@" + key + "@", value)
    Path("identity.h").write_text(identity)
    zig = args.cross_zig or args.appdir / "zig" / "zig"
    os.environ["ZIG_LIB_DIR"] = str(zig.parent / "lib")
    os.environ["HOME"] = str(work)
    os.environ.setdefault("ZIG_GLOBAL_CACHE_DIR", str(work / "cache"))
    os.environ.setdefault("ZIG_LOCAL_CACHE_DIR", str(work / "cache-local"))
    sys.path[:0] = [str(ROOT / "tools"), str(ROOT / "tools/installer")]
    from linux_install import FLAGS, TARGET, generate, read_disc

    target = ["-target", TARGET]
    cores = len(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else os.cpu_count() or 1
    jobs = min(4, max(1, cores - 1))
    cc = [zig, "cc", *target, "-I.", "-Isrc/runtime", "-Isrc/hw", "-I" + str(args.sdk)]
    if args.rq:
        rt = args.out / "rt"
        rt.mkdir()
        run(*cc, "-O2", "-fPIC", "-shared", "src/render/vulkan/rq_layer.c", "-o", rt / "rq.so")
        shutil.copyfile("src/render/vulkan/linux.json", rt / "rq.json")
    run(*cc, "-O2", "-UNDEBUG", HERE.parent / "test_pgxp.c", "src/runtime/pgxp.c", "-o", "test_pgxp")
    if not args.cross_zig:
        run("./test_pgxp")
    run(*cc, "-O2", "-UNDEBUG", "-Isrc/render", HERE.parent / "test_texcache.c", "src/render/texcache.c",
        "-o", "test_texcache")
    if not args.cross_zig:
        run("./test_texcache")
    run(*cc, "-O2", "-UNDEBUG", "-Isrc/render", HERE.parent / "test_panel_bounds.c",
        "-lm", "-o", "test_panel_bounds")
    if not args.cross_zig:
        run("./test_panel_bounds")
    if disc:
        gen = work / "gen"
        gen.mkdir()
        generate(read_disc(disc), gen)

        def compile_guest(src):
            obj = "gen/" + src.name + ".o"
            run(zig, "cc", *target, *FLAGS, "-Isrc/runtime", "-c", src.relative_to(work), "-o", obj)
            return obj

        archive = work / "game_code.a"
        with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
            run(zig, "ar", "rcsD", archive, *pool.map(compile_guest, sorted(gen.glob("*/*.c"))))
    shutil.copyfile(args.manifest / "overrides_table.c", "overrides_table.c")
    units.append("overrides_table.c")

    def compile_unit(entry):
        number, name = entry
        obj = f"{number:03d}.o"
        compiler = [zig, "c++", *cc[2:], "-std=c++17", "-Ithird_party/imgui"] if name.endswith(".cpp") else cc
        run(*compiler, "-O3", "-DNDEBUG", "-fno-strict-aliasing", "-c", name, "-o", obj)
        return obj

    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        objects = list(pool.map(compile_unit, enumerate(units)))
    run(zig, "c++", *target, "-O2", "-s", "-o", exe,
        *objects,
        archive, kit / "libimgui.a", game / "lib/libSDL3.so.0",
        "-Wl,-rpath,$ORIGIN/lib", "-lm", "-ldl", "-lpthread")
    if args.cross_zig:
        print("Linux link only, native tests pending", exe)
        return
    for folder in ("lib", "localization", "textures", "ui_design"):
        shutil.copytree(game / folder, args.out / folder)
    shutil.copytree(ROOT / "assets/localization/host_ui", args.out / "localization/host_ui", dirs_exist_ok=True)
    print("Private test only", exe)


if __name__ == "__main__":
    build()
