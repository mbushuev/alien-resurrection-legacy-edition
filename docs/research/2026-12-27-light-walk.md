# Deck lighting, ladder trim, uneven floors and weapon HUD • 27 December 2026

## Scope and build

Windows PC, private NTSC-U disc, 0.1.0-dev branch vanilla-restoration. The starting tree was 1b3354a. The previous packaged build was 33eda77fb9a1 (SHA-256 `85e9c71c6dab147200f2f6b01150407f3323849a7372b7cc4c2c97f6a5914049`). The first candidate 0cc3199dbe50 was superseded after the image motion test. Final build f310a530d7ae, SHA-256 `5be0a041ae38afa0b8b1464423bfcf5e1d61eaf900172aff167cf596c4e08def`. Git contains source, shader blobs and test tools only. The local package includes the personal presentation pack.

Tested on AMD Radeon 880M, Vulkan 26.11.2, D3D12 32.0.32029.2010. Release Ninja build, GCC 16.1, CMake 3.31.6, SDL 3.4.18, Vulkan SDK 1.4.350.0 with glslangValidator and spirv-cross. Python 3.10.11, NumPy 2.2.6, OpenCV 5.0.0. No Steam Deck session. Profile modern with Russian HD assets, hardware, MMPX 4x, 16x AF, mipmaps, Lanczos, MSAA 4, PGXP CPU/depth/cull, true colour, 16:9. The live profile had both lighting options enabled. Tests used isolated directories with copies of F5 at 47635 and slots 1–4 at 68439, 71146, 75125 and 83553. These are state-specific regression tests. No profile writes to the live directory or physical key events were required.

## Why the room lights looked unchanged

In the samples from slots 1, 2 and 4 the engine submitted zero dynamic lights. The lamps visible on those walls and floors come from texture and vertex colour. Slot 3 submitted one fluctuating native source in the flame scene. F5 at the sampled instant had just the flashlight. Changing only the dynamic light list would miss most of these views.

High contrast now uses the local energy and colour of the vertex lighting to drive diffuse fill and a broad view-dependent deck and ceiling reflection. The material response uses the existing roughness, edge, normal and cavity estimates. Dark unlit corners have no added ambient constant. Native point and segment lights use a softer radial cutoff with a squared quartic window, the same source range, cell masks, local illumination check, shadow visibility and a bounded GGX contribution. A four-level display filter takes bright samples only from the visible VRAM page, then mixes near and wide halos before the HD overlay. It compresses the response during flashlight warm-up and preserves strongly coloured paint. The four RGBA8 colour targets from 384×216 through 48×27 use about 430 KiB before driver overhead. They are allocated lazily. Movies, HD screens and non-play states skip this pass. Disabling high contrast keeps the lower-key lighting path.

Design references were [Filament's material and lighting model](https://github.com/google/filament/blob/main/docs/Filament.md.html) for microfacet roughness and finite light radius, [LearnOpenGL on bloom filtering](https://learnopengl.com/Guest-Articles/2022/Phys.-Based-Bloom) for downsampling bright regions and [Microsoft's shadow map guidance](https://learn.microsoft.com/en-us/windows/desktop/DxTechArts/common-techniques-to-improve-shadow-depth-maps) for receiver bias. This is an LDR approximation. Screen glow can extend past a silhouette, including bright weapon pixels. Baked lighting offers no source position or parallax-correct reflected scene. It cannot provide new occluders, volumetric scattering or true indirect transport.

Measured at restore +27 in the central rows 145–489 of 1280×720, excluding the sight box. Values are mean RGB code values out of 255. The PS1 column turns off modern lighting in the same profile. This isolates lighting and retains the other graphics options.

| Capture | PS1 light | 33eda77 | f310a53 | Pixels changed >3 in any channel since 33eda77 |
| --- | ---: | ---: | ---: | ---: |
| F5 ladder | 17.35 | 57.74 | 60.57 | 29% |
| 1 breach | 27.73 | 26.44 | 35.07 | 81% |
| 2 laser | 16.95 | 14.60 | 19.56 | 44% |
| 3 flame | 56.04 | 54.78 | 60.21 | 52% |
| 4 corridor | 21.43 | 20.41 | 23.69 | 39% |

## Flashlight and ladder

The earlier depth tie-break for the 8×32 mirrored strips remains. Matched faces use their geometric normal, rough finish and a small bounded distance offset plus slope tolerance for shadow reception. They still cast and receive shadows. Raising the light on every bright pixel washed out yellow arrows. That run failed the existing 500-pixel minimum with 243, 106 and 245 classified pixels. Masking the glow by saturation, excluding the sign from added material fill and reducing the halo in a strong beam restored 788, 682 and 777 against 798, 704 and 784 before. A first test pressing F at +1 failed to turn the lamp off. Pressing at +18 worked but the beam was still fading early in the turn. The final off control delays the turn to +156 and checks zero charge over the last 234 samples.

At 2133×1200 a scripted turn crosses three ladders. Each has 21 measured frames. The existing ladder_turn.csv homographies register front and side panels. For each panel, average BGR in rows 138–169 and columns 4–11 of the 16×180 rectified patch. Subtract the matching full-beam control without flashlight shadows and take peak absolute temporal second difference to isolate fast shadow variation.

| Ladder | Front before → after | Side before → after |
| --- | ---: | ---: |
| 1 | 21.95 → 3.09 | 9.55 → 7.66 |
| 2 | 0.08 → 0.15 | 0.78 → 0.21 |
| 3 | 0.14 → 0.13 | 5.39 → 2.36 |

Without subtracting the control, worst peak across all seams went from 20.17 to 9.65. Maximum normalised side colour steps went from 0.00572, 0.01042 and 0.00692 to 0.00313, 0.00988 and 0.00414. This is a reduction. Some side shimmer remains, particularly on the first ladder. Thin occluding rungs, the sign edges and motion at other ranges are outside the seam metric. No claim of complete removal across the campaign.

## Floor transitions and camera synchronization

Slot 4, straight ahead from +16 for 390 ticks. The standing eye offset relative to the actor can jump even while the actor advances steadily. The raw eye advanced by 38 units on one tick and moved backward 20 units on another. Filter only the horizontal offset, with two exponential stages of gain 0.22, and the absolute vertical coordinate with gain 0.43 or 0.24 across an abrupt lip. Each update uses guest tick distance. Reset on state, actor or room change, invalid scene, large discontinuity, non-standing stance, or after settling while idle. Enabled for US modern controls with CPU PGXP. The aim, gun, collision and guest positions remain untouched. Compare all 440 game and arms rows with the old release. They match exactly.

The first version had good coordinate traces but the peak image motion actually rose from 8.98, 10.00, 48.33 px to 10.08, 10.90, 48.92 px. Applying it on idle turns also displaced the reference ladder patches. Restricting motion to active walking plus settling fixed the pivot issue. Disabling PGXP tolerance or moving the shift to packet decode alone did not fix the motion test. A first valid matrix could still be the old one. A matrix trace at tick 83900 showed eye Y 481 at setup, then 499 at projection. At the next submission the old step was still being used. The production version updates the view basis when a changed transform matches the actual Q12 eye, samples the filter on the page flip before submission and applies its homogeneous shift after PGXP validation. The same translation reaches the lighting view. The default 2-pixel tolerance stays enabled.

Vulkan and D3D12 gave the same tracking results. Peak vertical and forward velocity changes fell from 27 and 31 to 2.03 and 7.32 game units per tick squared. Forward movement stayed in the range −15.17 to −2.11 in the measured interval. Actual images were checked with forward/backward Lucas–Kanade corner tracking, excluding HUD and gun regions, rejecting tracks missing the return point by one pixel or more. At 1280×720 the first two 16-frame windows (+274, +302) peaked at 3.53 and 4.41 px of median travel per frame versus 8.98 and 10.00. The +345 window contains a near sliding door. Its peak total motion remains 40.26 px versus 48.33. Peak frame-to-frame change in median vertical motion fell from 48.65 to 4.46 px. The door's horizontal translation continues. More runs near other slopes, moving platforms, wall intersections, other regions and stances would be needed to generalise. Guest frustum culling still uses the original eye.

## Sights and wheel

The launcher and F2 share a persistent legacy crosshair index. Zero keeps PS1, 1 brackets by default, 2 dot, 3 broken ring, 4 fine cross and 5 hidden. Classic HUD retains the stock path. The original guest targeting routine still runs. Replace only the expected eight LINE_F2 packets while retaining OT links. Unrecognised packet layouts use the original sight. SDF shapes use a white centre and dark edge. A synthetic offset of the native aim pair in isolated slot 4 revealed the first HD version was two display flips ahead. The three-entry queue now keys the point to scan-out. Compared 12 paired frames including return from (221,105) to (192,119). Maximum per-axis bright-pixel centroid error was 1.42 × 0.83 px at 720p. This checks native smoothing and presentation without a live enemy lock. All six style screenshots differ.

The weapon wheel reads the magazine from codes 48–55 and reserve from 56–63. Both the cards and centre show them in that order. The slot 4 pistol read 12 / INF, shotgun 4 / 12 and laser 40 / 47. A single R1 shot changed the shotgun to 3 / 12 in both the weapon trace and overlay. The synthetic full-inventory test also exercised two charge percentages. The first 320×240 test had only 0.77 px of bottom inset. Moving the count inward at small sizes fixed it. Three full-inventory cases, 7,236 passes and 1,428 visible HUD ticks passed. Minimum card insets were 1.04, 2.78 and 6.82 px in 4:3, 16:9 and 21:9. The initial localisation check caught unsorted keys and a missing PS1 label. The corrected lookup table has 300 sorted entries covering all 242 required keys. Inspected the Russian settings capture. The settings round trip and standalone PGXP assertions passed.

## Reproduction and performance

Use private copies of the indicated snapshots and an unused output path per run. Replace the shell variables below with the two package paths, local CUE, and the isolated state directory. Use Python with bytecode writes disabled.

```powershell
python -B tools/validation/check_light_walk.py $old $cue $states old room0 room1 room2 room3 room4 --scale 3
python -B tools/validation/check_light_walk.py $old $cue $states before steps --scale 3
python -B tools/validation/check_light_walk.py $old $cue $states lad0 rails depth --scale 5
python -B tools/validation/check_light_walk.py $new $cue $states final steps assist0 assist1 ammo fired room0 room1 room2 room3 room4 stock0 stock1 stock2 stock3 stock4 style0 style1 style2 style3 style4 style5 --scale 3
python -B tools/validation/check_light_walk.py $new $cue $states ladf rails depth railoff --scale 5
python -B tools/validation/measure_light_walk.py lad0 ladf before old final numbers
python -B tools/validation/check_light_walk.py $new $cue $states d3df room4 style1 ammo steps --driver direct3d12 --scale 3
python -B tools/validation/check_hud_campaign_layout.py $new $cue full $states --group full --jobs 2
python -B tools/validation/check_russian_ui.py
```

For host cost, run the motion case at scale 5 with one worker in old/new/new/old order. Include headless display passes via trace-hud-layout, skip offsets below 40 and exclude +237, +350 and the next two samples for each screenshot. Sum the first two microsecond columns of the perf trace. Each run yielded 394 samples. Median / P95 / max in ms were 3.71 / 4.81 / 12.54, 3.96 / 5.07 / 12.84, 3.78 / 4.72 / 10.85 and 3.57 / 4.44 / 10.28. The average of the two medians rose by 0.23 ms. No retained sample exceeded 16.67 ms. These are headless host measurements including GPU submission and waits. They do not measure screen presentation, live input or every combat scene. The gallery UI was checked with a local Node DOM stub for ten pairs, chart data and slider behaviour. All 23 PNGs decoded at 1280×720.

## Storage

The final private folder `AlienResurrectionLE-0.1.0-dev-f310a53-windows-x64-private` holds the game, LE-check/index.html, 23 original captures and LE-check/Validation.zip. Verified all 84 ZIP members by CRC, the saved patch, proof extracts, metrics, scenarios and local image references. Archive length 20,944,879 bytes, SHA-256 `1a806c26967cba147d14d88109b6704e2271334c9ed29b713d09d7f03b5d9b08`. No save or runtime is in the archive. A first archival attempt failed on an incorrect Python list slice. Rebuilt and verified before cleanup. Early trace parsing attempts included a malformed tag and a steps0 path mismatch. Re-ran against complete tagged logs. The no-tolerance run only tested a hypothesis. The final package uses normal validation. The 240-line inset failure was reproduced on the development build. The unmodified layout validator then passed after the card adjustment. Final driver and scene measurements used the packaged executable.

Initial C/D/E free bytes were 24554745856 / 206632910848 / 28669689856. Pre-cleanup free bytes were 24521166848 / 206632910848 / 37089607680. Storage changed independently during this PC session. The isolated build-lightwalk scratch folder contained 2,033 files, 9,013,434,429 bytes. The intermediate 0cc3199 package was an exact 37-file duplicate of its staging directory, 48,852,714 bytes. Checked absolute paths, reparse points, old and final package digests and live saves against the five state copies. No test process was running. No input emulation outside the game or temporary live config changes.

Both scratch and duplicate package paths were absent after cleanup. Final C/D/E free bytes were 24520134656 / 206632910848 / 46157860864. Rechecked both retained executables, local ZIP, HTML, profile INI, card, quicksave and four slots. Hashes matched their pre-cleanup values. No test processes remained. No files on another device were used.
