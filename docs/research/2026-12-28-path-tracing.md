# Section-wide light transport, 28 December 2026

## Goal and scope

Reborn on Windows x64, vanilla-restoration. Starting source 310f4ba, reference package ece755b. The player wanted an optional path tracer with cold-start reflections of rooms behind the eye, with a small cost at 60 Hz. Keep the known local renderer as the default. Use NTSC-U SLUS-00633 with the user's private files. No asset, save, RAM image or game executable is included here.

## What supplies the scene

* The old local BVH accepts current PGXP draws and retains large repeatedly observed surfaces nearby. Those draws alone cannot supply an unseen rear wall.
* In the US build the relocated MAP pointer is at 0x800a4758. Offsets 0, 4, 8 and 32 point at 12-byte vertices, 20-byte triangles, 12-byte quads and 40-byte room records. Counts are 16-bit at 40, 42, 44 and 50. Indices reference vertex words. The triangle strip splits 012 and 123, with opposite winding. Baked vertex RGB is at 6, 7 and 10. The alternating bytes also carry lighting updates, which should not freeze a flash into the index.
* Material base is 0x800b94c8 + 16 times the halfword at 0x800a474c. A polygon supplies the byte offset at 6 or 8. Quads fetch four UVs at offsets 0, 4, 8, 10. Triangles keep their own UVs. TPAGE and CLUT agree with the inline triangle records across ten local states. Decode indexed 4/8-bit and direct 16-bit VRAM once. The existing filtered 8 by 8 RGBA proxy provides coverage, colour and emitter statistics.
* Early exploratory scripts misread a vertex count as a triangle count and mismatched array dimensions. Corrected the header offsets before implementing the parser. Matched 375 of 510 distinct rounded visible coordinates in the earlier private probe, which also includes non-MAP geometry. All 494 matched quad triangles followed one of the two strips. On slot 8 the loaded MAP has 5626 vertices, 476 triangles and 4927 quads across 12 rooms.
* Validate relocated spans, room ranges, material and vertex references before using them. Build a threaded box hierarchy once per MAP and upload it independently of the local tree. The section, pointer, material base, reset epoch and restore invalidate reuse. Section lighting includes off-screen emitters and occluders. Local triangles can still provide closer objects in the first glossy hit. These are two different sources of geometry.
* Camera visibility uses the original rasterized receiver, with its material response, depth and normals. Split into cosine-weighted diffuse and Fresnel-weighted glossy paths in world space. Trace up to three further intersections per path across the section. Each hit accumulates outgoing radiance from the vertex-lit surfaces with throughput from the preceding albedos. At the first secondary hit, importance-sample a live lamp, segment or flashlight and trace a section visibility ray. Reproject the previous 320 by 180 half-float buffer using the actual display page's transform. Reject mismatched depth or discontinuities, reduce history weight during motion and resolve respecting receiver depth.
* Limits include reduced secondary resolution, finite depth, approximate diffuse reflectance and clamping of rare bright hits. Direct illumination and primary coverage use rasterization. Alpha masks are coarse. No refraction, hidden animated pose reconstruction or geometry streamed from future sections. A static surface can retain its original palette and an unseen moving door or enemy can be missing. Mesh cap 32768 triangles, 512 material entries, up to 64 rooms. Invalid or unsupported MAP data falls back to local rays. No dedicated ray tracing API required.

## Test setup

Windows PC, AMD Radeon 880M. GCC 16.1, Ninja 1.12.1, CMake 3.31.6, SDL 3.4.18, Vulkan SDK 1.4.350.0 and SPIRV-Cross. Generated private sources with tools/generate_local.py using USA Track 1. The generator logged 29 and 2 warnings in its two passes. Built Release with GAME_CODE=recompiled. Regenerated the checked-in shader header using tools/compile_shaders.py. First shader compile failed because a macro also renamed the tile struct member. Renamed the helper and regenerated all backends. Direct3D 12 and Vulkan were executed. Metal source generation alone does not verify a Mac.

Work area build-ptroom was created for these runs. State inputs were copies from the Reborn profile. No Steam Deck work. Initial free bytes C 24129454080, D 174218764288, E 41209679872. User had a separate ece755b process during exploration and closed it for measurements. The profile config changed during that period. Keep the user's version. All test launches have isolated save directories and scripted input scoped to that process.

## Iterations

* First pass used only static outgoing radiance and 0.075 normal-incidence reflection scale. On the slot 2 door at +27 the rear cut changed 81304 pixels but only 5338 by three or more channel codes, peak 5. Added a live light sample, increased normal-incidence response on suitable materials and tightened the motion history. Limited the rear control to the static index so the camera cache cannot explain the difference. Initial exploratory cut changed zero pixels in the starting view of slot 8. A floor with no qualifying rear ray in that view is a useful negative control.
* A paced headless warm-up on 7.8 with overlapping user activity measured 57.933 FPS and eight intervals above 25 ms. Discard for comparison. Saved a private lead at 2170. Subsequent isolated window tests used that same lead. First prototype 58.372 FPS, work p95 20.275 ms versus ece755b 59.236 FPS, 18.207 ms. With dynamic lighting 59.280 FPS, 18.743 ms. No gaps over 25 ms in these three isolated runs. Do not infer a speedup from small differences between runs.
* First slot 8 rotation pair at 5x, MSAA 4x with the torch gave 59.827 and 59.825 FPS. Slot 2 with the new lighting gave 59.830. First 3x stationary series on slot 2, ticks 42 through 49 inclusive, x 240 to 939 and y 120 to 529, temporal per-pixel maximum-channel standard deviation p95 was 0.86 codes with path tracing versus 0.50 with local rays. This is a sample, not a guarantee of zero noise.

## Regression and reproduction

Private package 37c0ff1a1826 built with tools/build_windows.ps1 in Release. The folder beside the repository is AlienResurrectionReborn-0.1.0-dev-37c0ff1-windows-x64-private. 46 files, 198745522 bytes. EXE SHA-256 5d6078a4eaa29bdd242f5df086cc6407ebe58d9b30aca9b02fa717135fe218ca. The six localized launcher files match source, the private splash matches ece755b, and SDL3 and FFmpeg are present. No changes were made to the old package.

Use a separate directory for each output. EXE and CUE stand for absolute paths to that package and the US disc, SAVES is a private directory with copies of quicksave.state and slot-01.state through slot-09.state. The fixture HOST times were 47635, 140146, 181333, 75125, 83553, 174896, 91549, 98050, 107583 and 129263. Different saves can have different optical results.

```text
gcc -O2 -Wall -Wextra -Werror -Isrc/render src/render/ray_scene.c src/render/section_scene.c src/render/texcache.c tools/validation/test_section_scene.c -o section.exe
section.exe SAVES/quicksave.state SAVES/slot-01.state ... SAVES/slot-09.state
python -B tools/validation/check_host_ui.py
python -B tools/validation/check_russian_ui.py
python -B tools/validation/check_path_tracing.py --exe EXE --cue CUE --states SAVES --out cold
python -B tools/validation/check_path_tracing.py --exe EXE --cue CUE --states SAVES --out d3d --driver direct3d12 --slots 2 8
python -B tools/validation/check_room_rays.py --exe EXE --cue CUE --states SAVES --out local
python -B tools/validation/check_room_rays.py --exe EXE --cue CUE --states SAVES --out traced --path-tracing
```

* test_section_scene checked node escapes, coverage of every face, bounds, invalid pointers and corrupt indices on all ten files. Compile tools/validation/test_settings.c with src/platform/settings.c, the generated identity header, src/platform, generated game headers and SDL3. Its INI round trip passed all 16 combinations. Both localization checks passed, 402 entries in each of six languages and 257 required keys. Launcher and F2 share the toggle. No manual interaction with F2 was used to claim a visual check.
* The 3x 1280 by 720 Vulkan rear control loads two independent instances from the same state at frame 800. No player input. The first local frame must have zero retained faces. --no-path-rear removes only a first glossy MAP hit behind the plane through the eye, leaving live local meshes, diffuse paths, panel lighting and all other rays intact. Compare maximum absolute RGB channel deltas at +9 and +27. Each load produced one section index. Seven saves showed a nonzero difference, four had some pixels changing by at least 3. Slots 4, 6 and 8 face no qualifying reflected surface at those instants. These are ten views in four distinct MAPs, not ten levels.
* Slot 2 has 23 rooms, 11379 static faces against 667 initial local faces. At +9, 91157 pixels changed in Vulkan, 12351 by at least 3, peak 10. D3D12 returned 91140, 12353, peak 10. At +27 Vulkan returned 90755, 12272, peak 10. The difference clusters on both metallic side panels at door height. The mask and maskcut runs used the same slot and options with --no-reflections. Both raw PNG pairs at +9 and +27 were byte-identical across the rear cut. Slot 8 starts with 620 local and 10330 static faces in a 5568032 byte buffer.
* The pre-package local renderer passed the 17-case optics regression. The first path iteration gave a registered excursion of 0.67 by 0.69 px but failed the same floor test. The maximum left, centre and right excesses in the red channel were 4.19, 2.16 and 2.39 versus the unchanged 4-code limit. The problem was a coherent specular image on rough shallow bevels. Weighted the coherent lobe and shoulder by material polish without weakening the entire lighting pass. The final package passed all 17 path cases. Registered drift in slot 4 was 0.70 by 0.66 px over 15 views. Slot 8 excess fell to 2.61, 1.72 and 1.35. Mean row residual 0.271, off-screen caster contribution 12.19 to 13.42. Local reference 1.88 by 0.53 px, 2.38, 1.29 and 1.27, residual 0.253 and shadow contribution 7.01 to 8.86. Local captures use the identical local code from the development build before the path-only polish adjustment. The metrics are in private CSVs.

## Package frame timing

Vulkan window on a 120 Hz display, timer pacing, VSync, 16:9 5x, MSAA 4x, MMPX 4x and mipmaps, AF 16, Lanczos, full PGXP depth, world depth, forced flashlight, modern controls, HUD and lighting. The benchmark preset is --profile legacy plus the explicit overrides in check_frame_time.py. It is not a measurement of every setting in the player's own INI. Only one windowed instance at a time. No private save is modified. Example commands (TEXTURES is the package textures directory).

```text
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES lead 7.8 --modern --torch --full-depth --path-tracing --save-lead
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES local7 7.8 --modern --torch --full-depth --window --state lead/lead.state
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES path7 7.8 --modern --torch --full-depth --window --state lead/lead.state --path-tracing
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES door pan --modern --torch --full-depth --window --state SAVES/slot-02.state --path-tracing
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES grille pan --modern --torch --full-depth --window --state SAVES/slot-08.state --path-tracing
```

All following rows are the packaged EXE. The warm state is reproducible with the lead command. Use new output directory names on repeat. Each combat pass uses frames 2200 through 3139 with 840488 draws. The pan route applies +6 counts per frame for 170 frames and then -6 for 170 after a short pause. Work includes measured render waits. Intervals use pacing clock differences. A short queue is an estimate of margin. It is not an audio dropout count.

| Run | Route | Transport | FPS | Work p95 ms | Interval p95 ms | Max ms | Over 25 ms | Dropped samples |
| --- | --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| shiprt | 7.8 | local | 59.679 | 15.176 | 17.364 | 21.109 | 0 | 0 |
| shippt | 7.8 | path | 59.217 | 17.423 | 17.844 | 27.301 | 2 | 0 |
| ship8 | slot 8 | path | 59.826 | 6.130 | 17.135 | 17.577 | 0 | 0 |
| ship2 | slot 2 | path | 59.828 | 6.185 | 17.092 | 17.463 | 0 | 0 |
| shippt2 | 7.8 | path | 59.126 | 18.869 | 19.108 | 22.205 | 0 | 0 |
| shiprt2 | 7.8 | local | 59.614 | 15.411 | 17.494 | 21.954 | 0 | 0 |

Across the two orders the mean went from 59.65 FPS to 59.17 FPS, about 0.8 percent lower. In the first comparison frames 2775 and 2785 crossed 25 ms. Neither crossed that threshold in the second comparison. Tail cost is still higher than the local path. No dropped samples were logged. This does not measure actual device underruns or guarantee 60 FPS throughout the game. The combat MAP at the measurement point had three rooms and 2232 faces. The unmeasured lead briefly exposed a different 10-room MAP before relocation completed. Compare the room and face counts, not just the section ID.

The private evidence folder Reborn-path-checks-37c0ff1 sits beside the repository. index.html compares six scenarios across 26 frame pairs with the original PNGs. The JS navigation check walked all 26 pairs. The registration, tilt, ramp, switch and two rear-control CSVs preserve measurements. section2.csv is the final standalone CPU test. timing.csv includes the warm-up and development attempts. frame_times.csv.gz keeps frame, work, clock, flip and queue counters for the package runs. Check SHA256SUMS.txt before reusing captures.

Suggested follow-up is to profile the GPU around frames 2750 to 2791, model animated doors independently of camera submission, and check other regions before expanding the US parser. Additional levels and extended thermal testing remain unverified.

## Cleanup

The report, package and private evidence were read back before removing build-ptroom. Confirmed the absolute path, no tracked entries or reparse points, 1172 files and 2452532871 bytes. Removed the generated game sources, tool outputs, temporary binaries, duplicated package staging, private test states, lead, logs and intermediate screenshots with that tree. Verified absence and checked the package hash and 58 evidence checksums again. No test process or simulated input remained. The saves, previews and cards matched the original hashes. The profile hashes including configuration matched the snapshot after the user's session closed. Free bytes after cleanup C 24104050688, D 174218764288, E 40839512064. No outstanding test files on another device.
