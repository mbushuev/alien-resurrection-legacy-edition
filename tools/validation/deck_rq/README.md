# Steam Deck Ray Query experiment

This is a private Linux comparison host for the RebornSetup-1647479-x86_64.AppImage kit. It reuses the locally compiled game archive. Keep the executable, kit, user data and captures private. Normal builds retain the software BVH. Never register rq.json or install rq.so globally.

## Build on the Deck

Use a fresh scratch directory outside both the game and source trees. Supply the existing game location, the directory of the extracted AppImage and an include folder containing SDL3, vulkan and vk_video headers. The test used SDL 3.4.18, Vulkan SDK 1.4.350.0 and the AppImage's Zig 0.14.1. System commands needed include git, nm, python3, glslangValidator and spirv-val. Reproduction settings, commands for making lead.state and measurements are in [the research notes](../../../docs/research/2026-12-29-deck-render.md).

```sh
# Set GAME, APPDIR, SDK, QA and REPO to absolute paths first.
set -eu
umask 077
cd "$QA"
export TMPDIR="$QA/tmp" XDG_DATA_HOME="$QA/data" XDG_CONFIG_HOME="$QA/conf"
export XDG_CACHE_HOME="$QA/cache" MESA_SHADER_CACHE_DIR="$QA/cache" XDG_STATE_HOME="$QA/state"
mkdir -p tmp data conf cache state
test ! -e config.ini
cp "$HOME/.local/share/AlienResurrectionReborn/config.ini" .
lab="$REPO/tools/validation/deck_rq"
python3 "$lab/build.py" --game "$GAME" --sdk "$SDK" --appdir "$APPDIR" --out "$QA/sw"
python3 "$lab/build.py" --game "$GAME" --sdk "$SDK" --appdir "$APPDIR" --out "$QA/rq" --rq
unset DISPLAY
export SDL_VIDEODRIVER=wayland WAYLAND_DISPLAY=wayland-0
run() {
    "$1/AlienResurrectionReborn" --window-test --save-dir . --skip-intro --renderer hw \
      --trace-perf --trace-av --load-state 800:lead.state --frames 3140 \
      --stick 2300:1000:128:0:128:128 --press 2890:r2:6 --force-flashlight
}
test -s lead.state
run "$QA/sw" > sw.log 2>&1
(
    export VK_LAYER_PATH="$QA/rq" VK_INSTANCE_LAYERS=VK_LAYER_REBORN_rq
    run "$QA/rq"
) > rq.log 2>&1
grep 'Built .* section triangles' rq.log
python3 "$lab/report.py" sw.log rq.log
```

Set REBORN_RQ_TIMING=1 for the hardware invocation only to collect optional per-pass GPU timestamps in a fresh ticks.csv. Capture images in separate runs. Use the same state and temporal history. The script applies hardware.patch only to the fresh output copy. It does not update the installed program or its profile.

## Testing a generator change

By default the comparison host links the installed game's existing archive. Renderer-only rebuilds do not pick up inlined PGXP changes. Use `--game-code /absolute/path/to/game_code.a` on both builds to compare the same new local translation without replacing the installed archive. Use only a trusted archive generated locally for the same disc, kit and target. See the [second Deck measurements](../../../docs/research/2026-12-29-deck-frame.md) for reproduction and limits.

## Constraints

* Single SDL Vulkan device and graphics recording thread, default queue family exposed first. The layer requires the Deck RADV extension and feature set and the tested SDL render-pass path. Its fail-fast checks and device creation requirements make it unsuitable for general deployment. Missing prerequisites are errors in the test build. Use the standard executable for the regular fallback.
* One immutable BLAS per section, a pooled moving BLAS per display page and a two-instance TLAS. Whole solid faces use Vulkan opaque geometry, cutouts use the 64×64 coverage test, and glass, sprites and arcs keep software traversal. The BLAS order and shader material indices must match. Dynamic resources are held through command buffer reuse. Section replacement waits for device idle.
* Benchmark with section Path Tracing enabled throughout. Do not mix with live renderer reconfiguration or experiment-only rear-class omission switches. Hardware triangle ties and first-hit order can differ from software. This test does not qualify every driver, map, overlay or mode.

## Separate local play test on the Deck

Use a fresh private folder with `Launch-Reborn-RQ.sh` (executable, LF line
endings) at its root. Place the above RQ build in `runtime/` with the game,
lib, localization, textures, ui_design, rq.json and rq.so together. Copy any
local movies to `runtime/movies/`. With the game closed, copy the existing
`AlienResurrectionReborn` profile directory, including config.ini, saves,
previews and cards, into `profile/` under that same private folder. Check
that the image path is valid. Use independent files and keep progress in
each profile separate.

Launch the script from a shortcut. It enters play directly with the private
Vulkan layer and an explicit save directory. Launching the binary inside
runtime directly bypasses both. Keep Path Tracing enabled and use the
standard installation for renderer changes. The single-device restrictions
above still apply. The test layer now prepares a bounded reserve of common
SDL descriptor pools between allocation bursts. See the [Deck CPU and
frame timing measurements](../../../docs/research/2026-12-29-deck-spikes.md).
