# Steam Deck backend comparison

This is a private Linux comparison host for the RebornSetup-1647479-x86_64.AppImage kit. It builds the production game host from source and uses the kit for Zig and ImGui. Keep the executable, kit, user data and captures private. Normal builds support the same optional Vulkan module. Never register rq.json or install rq.so globally.

## Build on the Deck

Use a fresh scratch directory outside both the game and source trees. Supply the existing game location, the directory of the extracted AppImage and an include folder containing SDL3, vulkan and vk_video headers. The test used SDL 3.4.18, Vulkan SDK 1.4.350.0 and the AppImage's Zig 0.14.1. Export the file list and override table with CMake on the source host. Copy this directory to the Deck together with the same source revision. A new translation needs Python 3 and the player's local US disc. Reproduction settings, commands for making lead.state and measurements are in [the research notes](../../../docs/research/2026-12-29-deck-render.md).

```sh
# On the source host from the repo root, with a new absolute output path:
cmake "-DOUT=$MANIFEST" -P tools/validation/deck_rq/export.cmake
# On Deck set GAME, APPDIR, SDK, QA, DISC, MANIFEST and REPO to absolute paths.
set -eu
umask 077
cd "$QA"
export TMPDIR="$QA/tmp" XDG_DATA_HOME="$QA/data" XDG_CONFIG_HOME="$QA/conf"
export XDG_CACHE_HOME="$QA/cache" MESA_SHADER_CACHE_DIR="$QA/cache" XDG_STATE_HOME="$QA/state"
mkdir -p tmp data conf cache state
test ! -e config.ini
cp "$HOME/.local/share/AlienResurrectionReborn/config.ini" .
lab="$REPO/tools/validation/deck_rq"
python3 "$lab/build.py" --game "$GAME" --sdk "$SDK" --appdir "$APPDIR" --out "$QA/rq" --manifest "$MANIFEST" --disc "$DISC" --rq
unset DISPLAY
export SDL_VIDEODRIVER=wayland WAYLAND_DISPLAY=wayland-0
run() {
    "$QA/rq/AlienResurrectionReborn" --rt-backend "$1" --window-test --save-dir . --skip-intro --renderer hw \
      --trace-perf --trace-av --load-state 800:lead.state --frames 3140 \
      --stick 2300:1000:128:0:128:128 --press 2890:r2:6 --force-flashlight
}
test -s lead.state
run software > sw.log 2>&1
run auto > rq.log 2>&1
grep 'Built .* section triangles' rq.log
python3 "$lab/report.py" sw.log rq.log
```

Set REBORN_RQ_TIMING=1 for the hardware invocation only to collect optional per-pass GPU timestamps in a fresh ticks.csv. Capture images in separate runs. Use the same state and temporal history. The comparison uses the same executable and profile in both runs. Check `Path Tracing backend` in both logs. Remove the optional module from a disposable copy to exercise fallback.

## Testing a generator change

Use --disc after changes to the generator, override lists or inline PGXP functions. The old installed archive can predate the AURIGA wrappers. For renderer-only comparisons, pass `--game-code $QA/rq/build/game_code.a` instead of `--disc` on subsequent builds to compare the same new local translation without replacing the installed archive. Use only a trusted archive generated locally for the same disc, kit and target. See the [second Deck measurements](../../../docs/research/2026-12-29-deck-frame.md) for reproduction and limits.

## Constraints

* A single SDL game device records on one graphics thread. The private layer intercepts the SDL Vulkan render-pass path. The launcher creates its own ordinary device first. Unsupported devices and missing modules use the portable shader path. Driver failures after device creation, including allocation errors, can still terminate the process.
* One immutable BLAS per section, a pooled moving BLAS per display page and a two-instance TLAS. Whole solid faces use Vulkan opaque geometry, cutouts use the 64×64 coverage test, and glass, sprites and arcs keep software traversal. The BLAS order and shader material indices must match. Dynamic resources are held through command buffer reuse. Section replacement retains the preceding acceleration structures until the build fence permits retirement.
* Benchmark with section Path Tracing enabled throughout. Do not mix with live renderer reconfiguration or experiment-only rear-class omission switches. Hardware triangle ties and first-hit order can differ from software. This test does not qualify every driver, map, overlay or mode.

## Separate local play test on the Deck

Use a private folder with Launch-Reborn-RQ.sh at the root and the executable, lib, localization, textures, ui_design, optional movies and rt/ below runtime/. Put an independent copy of the complete profile in profile/AlienResurrectionReborn. With the game closed, verify the disc path and compare the copies before launching. The script opens the launcher, sets the profile path and lets the game load its module. Do not export Vulkan layer settings for the launcher or desktop. The profiles progress independently. See the [backend measurements](../../../docs/research/2026-12-29-rt-selection.md).
