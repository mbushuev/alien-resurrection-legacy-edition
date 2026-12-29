# Building Alien Resurrection: Reborn

The standard packages use interpreted execution. For local linking see [Windows setup](LOCAL_SETUP.md) and [Linux and Steam Deck setup](LINUX_SETUP.md). Local static recompilation requires your own disc. The working tree version comes from `VERSION`, independent of upstream releases.

## Contents

* [Game code: recompiled or interpreted](#game-code-recompiled-or-interpreted)
* [macOS](#macos)
* [Windows](#windows)
* [Linux](#linux)
* [Shaders](#shaders)
* [Development packages](#development-packages)
* [Command-line options](#command-line-options)
* [Repository layout](#repository-layout)

## Game code: recompiled or interpreted

The CMake option `GAME_CODE` selects the output.

* `installer` builds the Windows or Linux host objects without a game program or
  interpreted stubs. The entry points are `tools/installer/build_setup.py` for Windows
  and `tools/installer/build_linux_setup.py` for Linux x86_64.

* `recompiled` (the default when `src/gen` exists): the C that
  `tools/generate_local.py` or `tools/regen.sh` translated from your disc is
  compiled in. Such a binary contains the game's code, so it is
  for your own use only.
* `interpreted` (the default otherwise): no game code in the binary. The
  game's executables are read from the player's disc image when they play
  and run by the port's MIPS interpreter, with the same enhancements
  (native hooks, precision geometry). This is what the releases use; it
  needs no disc image to build and runs the game at 2.5× real time or more
  on an Apple M1.

`--interpret` runs a recompiled build through the interpreter, for
comparison. A private USA build uses interpreted execution at the original CPU
budget and dispatches to recompiled code under boost. This keeps the measured
timing model for the intro, menus, demos and Vanilla. Regenerate older local
sources after changes to overrides, the recompiler or `legacy_sites.inc`.

With the same dependencies as an interpreted build, run these commands from
the repository root. Add the SDL3 prefix and compiler options for your system.

```sh
python -B tools/generate_local.py "../ISO/Alien Resurrection (USA) (Track 1).bin" build-local/gen
cmake -S . -B build-local/rc -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME_CODE=recompiled -DGAME_GEN_DIR="$PWD/build-local/gen"
cmake --build build-local/rc --target AlienResurrectionReborn -j 8
```

Use a new generated directory. The tool reads two programs from Track 1,
locates the BIOS setjmp calls and removes the temporary executable files.
Keep the entire build local. On Windows place the matching SDL3.dll beside
the executable or have it on PATH. The Windows packaging script defaults
to interpreted mode. For personal use only, pass `-PrivateSources build-local/gen`
to `tools/build_windows.ps1` with a separate build directory and your usual
`-SdlPrefix`. This creates a `-private` folder containing compiled disc routines.
Keep it out of release uploads. See [validation](LEGACY.md) for the optional
test target.

## macOS

Requirements: macOS, Xcode command line tools, CMake, Ninja, Python 3, SDL3
(`brew install sdl3 cmake ninja`).

```bash
tools/regen.sh
```

```bash
cmake -S . -B build -G Ninja && ninja -C build
```

`tools/regen.sh` extracts the disc filesystem into `disc/`, identifies the
Sony PsyQ library functions, and regenerates the recompiled C code in
`src/gen/`. It reads your disc image from `../ISO/` (or `TRACK1=/path/to/data.bin`, with `AlienResurrectionBinary/` as a fallback) and
needs `reference/psx_psyq_signatures`
(https://github.com/lab313ru/psx_psyq_signatures). Skip it for an
interpreted build.

```bash
tools/build_macos_app.sh
```

builds the release package `build-mac/release/AlienResurrectionReborn-<version>-macos.zip`:
a universal (Apple Silicon and Intel, macOS 11+) `Alien Resurrection Reborn.app`
with SDL3's official framework inside, ad-hoc signed (not notarized), plus
a README and the licenses. The app icon is original artwork
(`tools/make_icons.sh`).

## Windows

### Native MinGW-w64

Use PowerShell with GCC, G++, windres, strip, CMake 3.20+ and Ninja on PATH. The following example runs from the repository root. Check the SDL checksum against the pinned value in `tools/build_windows.sh`.

```powershell
New-Item -ItemType Directory -Path build-sdk
curl.exe -L --fail -o build-sdk/SDL.tar.gz https://github.com/libsdl-org/SDL/releases/download/release-3.4.18/SDL3-devel-3.4.18-mingw.tar.gz
if ((Get-FileHash build-sdk/SDL.tar.gz).Hash -ne '049b9dd711e3fb3f8d84feb998dfec54a75e17cf539c4a80ff4d058d839771cf') { throw 'SDL checksum mismatch' }
tar -xzf build-sdk/SDL.tar.gz -C build-sdk SDL3-3.4.18/x86_64-w64-mingw32
.\tools\build_windows.ps1 -SdlPrefix build-sdk/SDL3-3.4.18/x86_64-w64-mingw32
```

The unpacked directory is under `build-win-native/release/`. To build beside your ISO folder, pass `-OutputDir ..`. Existing package directories are protected. Use a new destination when rebuilding. Run `python tools/check_vanilla.py <exe> <USA.cue> build-test-run` to test a complete package with a fresh scratch directory. Keep only the report and needed evidence after review.

### Cross-compilation

The Windows package can also be cross-compiled from macOS (or Linux) with
MinGW-w64:

```bash
brew install mingw-w64
```

```bash
tools/build_windows.sh
```

The script downloads SDL3's official MinGW development package (pinned
version, checksum verified), builds into `build-win/` (interpreted; use
`GAME_CODE=recompiled` for a local recompiled build), and packages
`build-win/release/AlienResurrectionReborn-<version>-windows-x64.zip`: the
executable, `SDL3.dll`, a short README and the licenses. The executable
needs no other DLLs (Windows 10/11 ship the C runtime). Building natively on
Windows works the same way from an MSYS2 MinGW shell; MSVC is not supported
(the generated code uses GNU C extensions).

On Windows the renderer uses Vulkan and falls back to Direct3D 12 (Settings
→ Graphics API, or `--gpu-driver`); saves and `config.ini` live in
`%APPDATA%\AlienResurrectionReborn\`, along with `AlienResurrectionReborn.log`
when the game is not started from a terminal.

## Linux

```bash
tools/build_linux.sh
```

builds `build-linux-x86_64/release/AlienResurrectionReborn-<version>-linux-x86_64.tar.gz`
on a Linux machine (Ubuntu/Debian build dependencies:
`sudo tools/linux/install_deps_ubuntu.sh`). It compiles SDL3 from the
official source release (pinned, checksum verified) and ships it in `lib/`
next to the program, which finds it through its `$ORIGIN` run path; the C++
runtime is linked statically. Build on an old distribution so the result
runs on newer ones: the release is built on Ubuntu 22.04 (glibc 2.35).

On macOS (or anywhere with Docker, e.g. `brew install colima docker`),
`tools/build_linux_docker.sh` runs the same build in an Ubuntu 22.04
container (`ARCH=arm64` for arm64).

The renderer uses Vulkan; settings and saves live in
`~/.local/share/AlienResurrectionReborn/`.

## Shaders

The renderer's shaders are written once in GLSL (`src/render/shaders/`)
and compiled for every backend into `src/render/shaders_gen.h` (SPIR-V for
Vulkan, HLSL for Direct3D 12 compiled to DXBC at start-up, MSL for Metal).
The generated header is committed; after editing a shader run
`python3 tools/compile_shaders.py` (needs `glslang` and `spirv-cross`).

## Development packages

`VERSION` contains the independent semantic version. CMake reads the Git revision at configure time. Reconfigure after a checkout if you use a worktree or packed refs. A source tree without Git metadata or a CI revision reports `unknown`. The build ID appears in the launcher, logs, `--version` and platform metadata.

The read-only workflow in `.github/workflows/release.yml` builds the three interpreted packages on pushes to `vanilla-restoration` or `main`, on pull requests and on demand. It creates no tags, releases or external repositories. Static recompilation products must remain local.

## Command-line options

Options override `config.ini` for one run; most are for testing.

| Option | Meaning |
| --- | --- |
| `--version` | print the build ID and exit |
| `--import-card PATH` | copy a raw 128 KiB card to an unoccupied Reborn slot and exit |
| `--pgxp`, `--hd-textures`, `--automap`, `--extra-ammo`, `--limit-flashes`, `--infinite-flashlight` | opt into individual features |
| `--play` | start the game directly, without the launcher |
| `--disc PATH` | disc image: the `.cue` file or its folder (looks for `ISO/` in the working directory, `../ISO/` beside the application, then `AlienResurrectionBinary/`) |
| `--skip-intro` | skip the boot loader and intro movies (same as `--exe ALIEN.BIN`) |
| `--aspect W:H` | display aspect: `4:3` (default), `16:9`, `16:10`, `21:9` or `32:9` |
| `--fov DEG` | horizontal field of view in degrees, up to 100 (default `original`: 67 at 16:9, 53 at 4:3) |
| `--view-distance PCT` | how far the 3D scene fades to black, in percent of the game's distance, up to 300 (default 100 = `original`) |
| `--scale N` | internal resolution multiplier for the GPU renderer (default 1) |
| `--cpu-speed PCT` | estimated CPU speed, fixed at 100 by default. Higher settings allow adaptive boost |
| `--no-vsync` | present without vsync (lowest latency, may tear) |
| `--no-pgxp` | original PS1 geometry: integer vertices and affine (warping) textures |
| `--no-hd-textures` | the game's own textures instead of the HD replacements |
| `--textures DIR` | use only this texture pack folder |
| `--sprint-speed PCT` | player speed while sprinting (100 by default, 190 when enabled in Settings) |
| `--no-infinite-flashlight` | the flashlight battery runs down and recharges as in the original |
| `--enemy-damage PCT`, `--enemy-damage GROUP=PCT` | damage taken from all enemies / one kind (`alien_warriors`, `facehuggers`, `chestbursters`, `queen`, `newborn`, `marines`, `sentry_tank`, `acid_blood`), 0–200, default 100; repeatable |
| `--fullscreen`, `--show-fps`, `--sharp`, `--mouse-sens N` | as in the launcher |
| `--gpu-driver API` | `auto` (default), `vulkan` or `direct3d12` |
| `--original-stick` | both sticks through the game's own input handling (delay, 38% dead zone) |
| `--save-dir DIR` | folder for memory cards, `config.ini` and the quick save |
| `--renderer sw` | use the software rasterizer (pixel-accurate reference) |
| `--legacy-60` / `--original-rate` | USA gameplay target or original rate. Resets manual CPU speed. |
| `--legacy-balance` / `--original-balance` | Enable or disable specific USA balance changes |
| `--trace-game` | USA per-refresh timing, level and player diagnostics |
| `--trace-perf` | Host work and presentation time in microseconds, flips and renderer counters. See [performance testing](LEGACY.md#performance-testing). |
| `--trace-av` | Per-refresh flip count, mixed sample frames, queue depth and drops |
| `--interpret` | run a recompiled build's game code through the interpreter |
| `--headless --frames N --shot F:file.png` | run without a window, write screenshots (ignores `config.ini`) |
| `--record F:N:STEP:PREFIX` | write N screenshots, one every STEP frames from frame F, as `PREFIX_0000.png`… |
| `--press F:button[:len]`, `--stick F:len:lx:ly:rx:ry`, `--mouse F:len:dx:dy`, `--fuzz F:seed` | scripted / random input (testing; `sprint` and `map` are button names too; mouse motion in counts per frame) |
| `--launcher-shot file.png [--launcher-page settings\|controls]`, `--launcher-keys K1,K2,…` | render a launcher page to PNG / drive it with scripted keys (testing, docs) |
| `--overlay-keys F:T1,T2,…`, `--overlay-shot PREFIX` | from frame F, drive the in-game overlay with tokens: SDL key names (`F2`, `Down`, `Return`…), `pad:back+start[:ticks]` (a virtual controller), `WAITn`, and `SHOT` (writes the window with the overlay to `PREFIX_N.png`) |
| `--wav file.wav` | record the audio output |
| `--verify ADDR` | lockstep-check a recompiled function against the interpreter |
| `--watch ADDR[:LEN]` | log every store into a RAM range (debugging) |
| `--poke F:ADDR:VALUE[:SIZE]` | write a value (hex; 1, 2 or 4 bytes, default 4) into RAM at frame F (testing) |
| `--save-state F:PATH`, `--load-state F:PATH` | quick save to / load from PATH at frame F (testing; the frame counter is part of the state, so after a load frame-numbered options continue from the saved frame) |
| `--trace-bios`, `--log 3` | trace BIOS calls / verbose hardware logging |

## Repository layout

```
tools/            Python: ISO extraction, PS-X EXE loader, MIPS decoder,
                  control-flow analysis, PsyQ signature matching, recompiler
src/gen/          generated C (one function per MIPS function) — not committed
src/runtime/      CPU glue, scheduler, interrupts, HLE BIOS, GTE, interpreter,
                  lockstep verifier, disc/ISO9660 and memory card storage,
                  game enhancements (native.c)
src/hw/           PS1 hardware: DMA, timers, GPU command processor + software
                  rasterizer, CD-ROM, SPU, MDEC, controller port
src/render/       SDL GPU hardware renderer and presentation; shaders/ (GLSL)
                  and shaders_gen.h (compiled for Vulkan, Direct3D 12, Metal)
src/platform/     SDL3 frontend: launcher (Dear ImGui), settings/config.ini,
                  input bindings, window, audio, pacing, screenshots
third_party/      Dear ImGui (MIT), vendored
assets/textures/  texture pack shipped with the port (new artwork, no game data)
cmake/, packaging/  Windows cross-compilation toolchain and release files
docs/             building, architecture and reverse-engineering notes
docs/media/       README screenshots and animations
```

Local comparison media in `out/AlienResurrectionReborn-media` can be captured from your own disc with
`tools/make_media.sh` (headless runs of the port, scripted input, and
ffmpeg), so they can be regenerated after changes.

## Optional Vulkan Ray Query module

On Windows and Linux CMake looks for `vulkan/vk_layer.h` under the system include directories or `VULKAN_SDK`. Use `-DREBORN_VK_HEADERS=/path/to/include` to supply the include root, or `-DREBORN_VULKAN_RQ=OFF` for a portable-only build. Tested with SDK 1.4.350.0 and SDL 3.4.18. Regenerating the embedded shader header also needs spirv-val. The normal executable target builds the module if headers are available. For GAME_CODE=installer build the entire tree. The object target alone can omit the module and ImGui. The packaging scripts check `REBORN_RQ_BUILT:INTERNAL=ON` in CMakeCache.txt. Keep `rt/rq.json` and `rt/rq.dll` (Windows) or `rt/rq.so` (Linux) together next to the executable under rt. Do not register a system layer. The same executable can be tested without that directory.
