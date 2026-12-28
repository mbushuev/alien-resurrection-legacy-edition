# Steam Deck renderer work • 2026-12-29

Baseline 9cdd148, installed 1647479192d9 on Galileo. Same system, renderer, controls and saved 3× MSAA 2× Custom configuration as [the preceding measurements](2026-12-29-deck-pt.md). Initial bytes free PC C/E 21879291904 / 30393499648, Deck home/tmp 24401330176 / 7683903488. Battery full, no second game. Scratch build-deck-pt36 on PC, qa-pt36 on Deck. Tests use a private copy of config, saves and resources and isolated XDG, Mesa, Zig and temp dirs. No system install. Do not mix screenshot runs with performance runs. Use the same lead.state for both sides of image comparisons. The from-boot predecessor has a different temporal history and all eight PNGs differed. Unchanged relink vs installed from the same lead is bit-identical at all eight checks.

## Test setup

Desktop Mode Wayland window, US disc, 90.06 Hz VSync, torch, modern UI, headphones and all current graphics enhancements. As in the preceding note, save at 2170 from boot and load at 800 to repeat. Force forward at 2300, R2 at 2890, finish at 3140. Full = 2200 through 3139, busy = 2400 through 2699, near = 2740 through 2799. Eight screenshot ticks 2367, 2525, 2641, 2759, 2770, 2787, 2800 and 2930. Pass timings use Vulkan timestamp queries before and after each render pass, read back on command buffer reuse. Explicit test layer derived from Reborn-soldier-20261228/pass.c. Single device and recording thread. Time in ms, adjacent queue work may overlap. Group estimates aligned by ordered display passes from the end. Host results use the actual pace ticks. Do not count extra presents from screenshots in that alignment.

Extracted the installed build's AppImage in scratch. Used bundled Zig 0.14.1 targeting x86_64-linux-gnu.2.31 and installed private game_code.a. Recompiled gpu_hw.c with -O3 -DNDEBUG -fno-strict-aliasing and linked in place of kit/027.o. SDL 3.4.18 headers and Vulkan SDK 1.4.350.0 from PC. Deck glslang 16.3.0. No PC GPU timing. Kit paths are specific to 1647479. The initial local tar combining two absolute -C paths missed the Vulkan headers. Checked both separate archives before transfer. Initial timing inspection had an unset kit variable after listing the pass rows. Reran the analysis from the CSV.

## First trials

|Trial|Full FPS|Busy FPS|Near FPS|Near path|Near direct|Near filter|Near world|Near panels reflection|
|---|---:|---:|---:|---:|---:|---:|---:|---:|
|Installed + timestamps|46.18|41.11|34.42|7.983|6.611|1.162|7.323|3.498|
|A|46.08|41.18|34.05|8.964|6.389|0.742|7.277|3.510|
|B|47.22|42.31|35.18|7.987|6.376|0.743|7.330|3.499|
|Static Ray Query|52.83|50.55|39.00|5.693|5.490|1.162|7.325|3.495|
|First moving Ray Query|52.37|49.86|41.89|4.444|4.613|0.822|7.464|3.501|

A tried shader size optimisation, branch selection on slab misses, footprint reuse and unrolled visibility filter. Slower path tracing outweighed gains. B restricted changes to the filter and direct visibility. Per-channel differences vs stock at most 2/255, peak frame MAE 0.00018 RGB codes. Static Ray Query builds a BLAS/TLAS on section changes and sends its device address to the shaders. Reconstructed triangles from the world vertex and two edges. Non-opaque candidates check the existing 64×64 coverage bits. 4233 triangles in title and 2232 in 0807. All eight captures within 1/255, peak frame MAE 0.000057. This is native Vulkan hardware traversal through RADV. No claim of hardware acceleration of every shader operation.

First moving prototype builds a second BLAS for solid live faces only. Combines both via instances in one TLAS. Special layers (particles and translucent geometry) retain original traversal. Motion build time overlaps the interval tagged panel. A first shader generator error reused a source variable instead of the output header. Corrected before run. A timing-only run completed but two screenshot attempts aborted after the 2367 shot (comboShot, checkhw). SteamOS recorded no saved core for either. Standalone diag with no shots passed. A temporary backtrace in diagShot and matching non-stripped link located the stop in render_present at SDL_SubmitGPUCommandBuffer for the traced scene. Guard all changes to the installed binary and keep the prototype separate. An initial assertion in the follow-up script referenced the old lifetime hook. Corrected before retry.

## Motion, frame time and PGXP

Retain motion objects for both render pages and all command buffers referencing them until reuse. Fixed both intermittent submit aborts in the eight-shot route. Classify fully solid triangles into the first opaque geometry, keep material indices via a base offset for the second cutout geometry. For 0807 this was 2152 of 2232 triangles, for 0201 it was 5808 of 5946. Keep buffers mapped and reuse structures from retired commands. Only terminate on first hit for binary visibility, keep the closest blocker for the flashlight. The prototype through pgShot selected the TLAS type by checking the address of the static tree. This also matched neither dynamic tree, making the two-instance TLAS description invalid even though RADV completed these runs. Treat all pre-correction moving results as exploratory. The new layer selects by geometry type for both static and dynamic scenes.

|Trial|Full|Busy|Near|
|---|---:|---:|---:|
|Retain live buffers|52.38|49.74|41.70|
|Separate opaque geometry|53.41|50.73|44.88|
|Pool buffers|54.67|52.90|45.64|
|Any-hit where sufficient|54.84|52.79|46.85|
|Thread clock, no pass timestamps|54.71|52.42|46.81|
|PGXP shortcut|56.26|54.78|47.44|

Near pass estimates in early.csv were 3.293 path, 3.434 direct, 0.741 filter, 7.356 world and 3.497 reflection. Still 51/60 intervals over 20 ms. Pool in slots 1/2 measured 56.13/55.74 FPS, backing up 59.65/59.83. Linux host trace uses CLOCK_THREAD_CPUTIME_ID, not wall time. One duplicate test request hit the no-second-process guard and did not start a copy. Host near averaged 18.555 ms (p95 19.898) and slot 2 averaged 15.904 (p95 26.466). perf record -e cpu-clock:u -F 630 --delay 11800 on the unstripped copy showed pgxp_alu 24.96% and pgxp_load_word 12.04% of samples. Added untagged fast path for recompiled calls and skip byte-only reads. Deck test_pgxp passed. Near CPU 16.435 ms p95 18.074. pgShot vs stock worst channel delta 4 at 2770, mean absolute error 0.000332 on that frame. No frame rate claims from screenshot runs.

## Rebuilt comparison

Added tools/validation/deck_rq/build.py, a private, explicitly opted-in Linux benchmark build. It checks kit symbols, builds only replaced objects against the original archive, applies the hardware patch in a fresh source copy and validates the two Vulkan 1.2 Ray Query shaders. Stock builds retain the software BVH. No additional device extensions are requested by the game normally. Full regeneration on Windows changed only the two Vulkan blobs (direct_rt and visibility_filter). HLSL, MSL and the remaining blobs matched. spirv-val passed for both Vulkan 1.0 modules. PGXP tests passed natively on PC and Deck. Existing loaded settings and binary hashes were checked between launches.

The first wide lighting build had a missing shell variable for kit/014.o. The retry exposed exhaustion of a 64-command diagnostic table after the load (wide.log). Replaced it with a growable table created on the first render pass per command buffer and freed on shutdown. Measurement wide2 tried extra unrolling and -Os on traced world and reflection, yielded 56.41 / 55.25 / 46.90. No meaningful close improvement. Dropped those extra shader changes. Corrected the instance geometry type and avoided constructing a second CPU BVH for the same solid moving faces. The live mesh index keeps one empty node for the offset of the separately traversed special layers. Non-section fallback uses the software tree. Do not mix the hardware patch with the regular shaders.

|Build, same 7.8 lead|Full FPS|Busy FPS|Near FPS|Full p95 ms|Full above 20 ms|Near p95 ms|
|---|---:|---:|---:|---:|---:|---:|
|Original with pass timestamps|46.18|41.11|34.42|28.014|557 / 940|31.952|
|Software with PGXP and visibility changes|47.66|42.39|35.23|27.251|498 / 940|31.320|
|Hardware with pass timestamps|56.44|54.99|46.75|21.240|114 / 940|23.101|
|Hardware without timestamps|56.54|55.25|46.82|21.133|118 / 940|23.105|

All 940 flips, 839819 draw calls on the matched route and 50242 in the close encounter. Final near GPU estimates in fin.csv total 21.268 ms, world 7.359, panels reflection 3.508, direct 3.451, path 3.254, filter 0.742. Compare the same timing instrumentation on both sides. 16.698 ms average thread CPU time near (p95 17.812). This is separate from the overlapping GPU time. 54/60 close host intervals above 20 ms in finPlain. Measured frame pacing at the host, no input delay or panel scan-out measurements. The original host CPU counter was unavailable and logged zero. Static script and original draw order preserved across comparisons except for the hardware-only mesh layout. No change to internal scale, MSAA, light limits, ray counts, bounce counts, resolution or history.

The eight matched screenshots from swShot vs stock stayed within 2/255. finShot peak channel difference 4/255, peak frame MAE 0.000332. This does not establish exact equivalence in the entire game. Section 0201 slot 01 gave 59.11 FPS (19.267 ms p95, 9/420 above 20), slot 02 gave 57.57 (21.986 ms, 42/420 above 20) vs earlier 55.44 and 53.62. Slot 02 forward still 55.13, back 59.82, yaw 59.45.

Before adjusting prefetch, bootFinal from the menu averaged 55.65, near 46.81 FPS. Ticks 2363–2365 needed 55.196, 60.453 and 53.794 ms, with 56, 56, 32 uploads and 102, 34, 0 deferred. From lead the same sequence had one upload. Cache occupancy at 2200 through 2362 from boot was 56351 KiB, past the 55 MiB prefetch threshold despite room inside the byte cap. Considered an 80 MiB cap, rejected before running to preserve the explicit 64 MiB invariant of test_texcache. Testing a higher cold-entry threshold with no change in cap or per-frame allowance. Test harness archive includes test_texcache and rebuilds kit/034.o as well.

## Idle route and cold cache

A further run with --frames 4850 and no inputs covered the title section 001e plus transition to section 0109 at tick 3102 (5594 triangles, 5458 opaque, 17 lamps). Same 169594 and 643185 draws in both aligned windows respectively. Ticks 520–1999 host 59.78 original vs 59.76 hardware. Ticks 3200–4849 host 58.90 vs 59.35, p95 21.650 vs 16.951 ms, 168 vs 18 intervals over 20 ms, peaks 98.185 and 89.929 ms. Only 584 guest flips in those 1650 host ticks on each side. The demo figures measure host cadence including intermediate fields, not independent 60 Hz simulation. Section transition cost 13.49 vs 17.08 ms. This was before the cache experiment.

Linux trial warm raised cold admission from 55 MiB to 61 MiB inside the existing 64 MiB total. Same eight uploads per frame and pixel limits for opportunistic prefetch. Cold 7.8 from the menu now needed 1/0/0 uploads instead of 56/56/32 at 2363–2365 in both builds. Full software 47.73 FPS (near 35.17), full hardware 56.33 (near 46.91), zero deferred over the 940 ticks. Hardware maximum 39.408 at 2627, 30.520 ms on the CPU thread and no texture uploads there. Cold evictions 98 to 124. From the lead, 56.76 / 55.69 / 46.83 FPS. Eight control pictures had exactly the same error metrics as finShot. Slot 01 59.35 FPS (p95 18.745), slot 02 57.71 (22.080). However on the lead route this eagerly prepared too many variants, with uploads 714 to 981 and evictions 0 to 245. Test a narrower admission policy for the already prioritised shared actor mesh. The 64 MiB texture, eviction, per-frame and PGXP tests passed on Deck and the PC.

## Kept changes

One-group trial prioBoot: 55.73 FPS, peak 57.858 ms, same 56/56/32 upload spike. The first mesh alone does not cover the encounter. Prior [actor analysis](2026-12-28-sign-light.md) identified types 12 and 15 and their weapons. The final policy pauses the cursor before the extra variants at the original 55 MiB threshold. Only the two shared actor meshes and their weapon meshes can use up to the 61 MiB threshold on Linux. No room ID, tick number or forced fallback. New assertions in test_texcache cover the reserve on either platform. C syntax check of all changed game C files passed on PC. Both standalone tests passed on the native Deck builds. The rejected variant code is described above and preserved in the private experiment archive. An exploratory directory listing used an unsupported find option, rerun with the normal lowercase option.

Rebuild using the [Deck comparison harness](../../tools/validation/deck_rq/README.md) at c4578d0 following the normal renderer changes at d8d3f92. Sources can be sent as VERSION, src/{render,runtime,hw,platform}, tools/validation/{test_pgxp.c,test_texcache.c,deck_rq}. The original Linux installer kit provides the other object files. Final tests used no per-pass timestamps. Same controls as above.

|Final run|FPS|Busy FPS|Near FPS|p95 full ms|Max full ms|Over 20 ms full|Near p95 ms|
|---|---:|---:|---:|---:|---:|---:|---:|
|gSoft from lead|47.63|42.42|35.23|27.321|31.777|505|30.965|
|gLead from lead with Ray Query|56.46|55.11|46.80|21.428|32.582|117|23.269|
|gBoot from title with Ray Query|56.12|53.91|46.83|21.466|36.123|146|23.110|

The cold run had 34 uploads and 103 evictions in 940 measured intervals vs 240 and 98 before this change. Zero deferrals vs 136. Ticks 2363–2365 needed 1/0/0 uploads. From lead the same policy restored 714 uploads and zero evictions. Both runs had 839819 draws. gLead had 53/60 close intervals over 20 ms and all 60 over 16.67. Mean thread CPU 16.612 ms. This is a material gain over stock, short of a consistent 60 FPS. A stable 60 requires shortening the GPU critical path by about 4.7 ms in that encounter and also improving the longer host frames. The original software build without timestamps from [the previous session](2026-12-29-deck-pt.md) was 46.27 and 46.20 over the same lead route. Timestamp-enabled probe is used as the aligned reference for the pass comparison and private chart.

## Checks, limits and follow-up

Final gSlot1 and gSlot2 on the hardware build returned 59.16 and 57.57 FPS, p95 19.158 / 22.207 ms, 8 / 51 above 20 ms per 420, 138092 / 320274 draws. Forward movement in slot 02 still reached only 54.89 FPS. Both return walks reached 59.8. Final gShot compared against stock across the documented eight frames. Largest deviation at 2770 was 4/255 with 747 changed channel samples, MAE 0.000332. No sample differed by more than five in any frame. The prefetch changes did not increase the observed deviations.

This is a proof of hardware traversal, not a general-purpose SDL backend. There is no auto-enable, SteamOS configuration, installed game change or update package. New host binaries are private test artifacts and require the local game archive. A future production path should own device feature negotiation, dispatch and scene lifetimes inside the renderer, fall back on missing features, verify device loss, reconfiguration, multi-level transitions, omitted-class diagnostic behaviour and alpha-heavy motion, and avoid synchronous section changes. The next performance targets are the cost of shading overlapping opaque geometry and panel reflections, plus CPU outliers. Do not silently drop samples, image quality, enemy geometry or input responsiveness to meet a target. No campaign-wide guarantee. Demo host pacing is distinct from game animation cadence. Desktop Mode only, no input devices injected.

## Evidence before cleanup

gBoot's remaining 36.123 ms peak occurred at 2503, with 34.564 ms on the host thread, 0 uploads, 0 evictions, 0 deferrals and 210 µs acquisition. Other CPU outliers were also present. The 2363–2365 cache burst is fixed on the tested route. Its removal does not by itself solve all stalls.

Verified outside scratch on the PC in the project sibling Reborn-deck-render-20261229. evidence.tgz SHA256 2303082c94b69abadc23f96821c0470b3cac6bbabafecb88801803046237713f holds raw logs, sampled GPU load, probe and fin pass timings, selected RGB comparisons, one paired frame and variants, original file hashes, scripts and summaries. No copied game binaries, media packs, configuration or save files. experiments.zip SHA256 1560fa0e0bbe614928217872d67d58315d18d00b61562c9d62eb62e3b3e5c629 contains historical code and reproductions. One script archive attempt shadowed the zip variable. One aggregation attempt incorrectly expanded a regex during command assembly. Both retried successfully, archive integrity verified, compared selected PNG hashes and text results. Run python -B chart.py in the evidence directory for report.html with 94 ten-frame blocks per series. Verified three series, selectors and 940 guest flips per route. timings.txt and measurements include the raw and summary data for the comparison. Deck before deletion has 20849 entries in scratch including 17 perf and Zig cache links, no processes in the tree. Live binary, config and two save hashes verified. No system changes or open input states.

## Cleanup

Rechecked the capture digest, owner, tree digest, absence of mounts and active processes, then removed qa-pt36 with descriptor-based traversal and no following links. Verified absent, no running game, installed binary, config and two saves unchanged. Free Deck home/tmp bytes 24400150528 / 7683903488. PC removed exactly 41 named work files and verified build-deck-pt36 is gone. Last measured C/E free bytes 21827026944 / 18590253056. E free space varied substantially while testing. Retained PC evidence is 21793088 bytes, git loose objects about 4.4 MiB. No cleanup of other files. The final Windows default-codepage check caught a Unicode fraction in the CLI column title. Switched that title to ASCII and specified UTF-8 for Linux logs. Replayed probe, gLead, gSlot1 and gSlot2 locally and verified the same numbers. No runtime changes since the Deck tests.
