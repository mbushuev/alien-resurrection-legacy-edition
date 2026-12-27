# Oriented area lights and off-screen reflection checks, 27 December 2026

Windows x64, Reborn 0.1.0-dev. Starting tree 4be4ed9, private baseline binary 30cc14e. Both use the same local SLUS-00633 image, assets, OLED grade and switch timing. Private game data, captures and saves stay outside Git.

## Problem and implementation

The earlier pass recovered fixed lamp centers but forgot a source after 96 flips. It also treated each panel like a circular light, including through geometry between the lamp and its reflection. On slot 4 a long turn followed by a hold exhausted the original nine entries. The angle was stationary and the reflected signal fell to zero. A short yaw did not expose this.

- Derive physical axes and rectangle size from the UV-to-world derivatives and second moments of the original bright texels. Fix the emitting side on acquisition. After four observations within 1.5 units keep a stationary source across turns. Unconfirmed patches decay within 20 flips. Fresh dark observations fade the source. Save/section invalidation clears history. Keep 96 observations, rank up to 24 by energy and distance from the eye pivot, with 25% residency preference and a 1750–2250 unit fade.
- Draw a separate 6 × 4 atlas per PSX display page with 256² reversed D32 tiles, 9-unit near clip and tangent 2.5. Tag complete opaque world triangles on upload for one draw per light. Respect native cutouts, exclude weapons. Estimate blocker separation and apply five bilinear comparisons against the projected surface plane. Fall back to unshadowed area lights if the extra atlas cannot be allocated. The two depth targets together cost 12 MiB before driver buffering.
- Find a representative point on the rectangular source by bounded least squares against the reflection ray. Mix the angular highlight with a fixed local footprint. Attenuate weak tails. Use the actual scaled inverse for room cube shadow projections, face selection and lookup, with inverse-transpose normal correction. Preserve the separate flashlight pipeline.
- Store filtered pigment luminance in the upper half of the world-colour alpha range, retaining zero for cleared space. Add diffuse energy relative to existing illumination. Apply a local single-scattering approximation inside the panel's forward half-space, integrated along the visible path with a shadow test. The 768 × 432 contact pass samples three radii in eight directions, only collecting diffuse colour from facing neighbours. Use a coverage ramp on the final composite at the weapon silhouette. No history reprojection, noise animation or change to the original game clock.
- No changes to the Classic path, original disc, saves, user controls, grading constants, or gameplay. The new lighting uses the existing Modern contrast path. The reflection pass models light sources. It does not reconstruct every reflected object.

## Reproduction on PC

NVIDIA GeForce RTX 5070 Ti Laptop GPU, Vulkan 621.40. GCC 16.1, Ninja 1.12.1, CMake 3.31.6, SDL 3.4.18, SDK 1.4.350.0 and SPIRV-Cross. Python 3.10.11, NumPy 2.2.6, OpenCV 5.0.0, Pillow 12.3. Generated local code from the USA Track 1 binary with tools/generate_local.py (1767 + 302 functions, 29 + 2 existing warnings). Regenerate embedded shaders with tools/compile_shaders.py. Use tools/build_windows.ps1 with the local SDL prefix, generated sources and the 30cc14e private assets. Use fresh destinations for the following commands. EXE, CUE, STATES and TEX denote the packaged executable, local cue, state directory and packaged textures. ARROW is the preserved ladder fixture.

```text
python -B tools/validation/check_light_anchors.py EXE CUE STATES anchors --driver vulkan
python -B tools/validation/check_light_anchors.py EXE CUE STATES d3d --driver direct3d12
python -B tools/validation/check_optics.py --exe EXE --cue CUE --states STATES --driver vulkan --out optics --jobs 2
python -B tools/validation/check_lighting.py EXE CUE TEX ladder STATES/slot-04.state ARROW
python -B tools/validation/check_frame_time.py EXE CUE TEX timing 7.8 --modern --torch --window --full-depth
```

All validation uses isolated save directories. Light walks use headless hardware rendering, Modern 16:9 at 3×, 4× MSAA, MMPX4 with mipmaps and 16× anisotropy, Lanczos, full PGXP depth and Russian HD text. Frames are 1280 × 720. State counters F5, slots 1 through 7 respectively 47635, 68439, 71146, 75125, 83553, 174896, 91549 and 98050. Compare matched runs with and without --no-reflections. This switch removes the glossy term, leaving diffuse and volume. The panel-shadow control is --no-room-shadows. Slot 4 has no active point-light cube. Hold the view after --mouse +20:34:11:0 until --mouse +227:34:-11:0. Times are offsets from restore, converted by check_light_walk.capture.

## Development runs and failures

- Baseline 30cc14e, all eight static views, movement in 3 and 4 and paired controls. Slot 4 mean absolute reflection RGB at offsets 72, 100, 161, 205, 225 was 0.590, 0.404, 0, 0, 0. Pixels above three codes fell from 34537 to 27089 to zero.
- A and B almost lost the amber highlight. A diagnostic shader first lost a sampler to optimization, then a live sampler diagnostic showed near-plane blockers. Moving the near plane from 2 to 9 alone failed. Enabling depth clipping on the panel pass prevented its housing being clamped against the reversed near plane. C restored a steady 0.571 on the hold and a 7.93 red-code gain in the amber rectangle.
- D added contact light and haze. The first 22-case suite failed the weapon edge limit with a two-code maximum on slot 4. The interior was clean. The original bounce was sub-code on most surfaces. E added the rectangular closest point, filtered specular tails, coverage ramp, rejection of partial triangles and a wider contact gather. Both edge maxima fell to zero. F separated reflectance from illumination and passed the full optics suite with an edge maximum of one. Its held signal was 0.564–0.565. The squared pigment term made bounce very weak again. G uses pigment directly for energy and clips the scattering integral to the emitting side.
- A few reads attempted while captures were still in progress found no frame, including a yaw control. Reread completed pairs. Static slot 7 is in the paired run, outside check_optics.py. Never counted an absent image as zero contribution.
- H uses the closest part of a luminous segment to the reflected ray for highlights while retaining the original diffuse and BSP selection. The extra strength is limited to the lobe core. The 22-case Vulkan suite passed unchanged, including classic lighting, warm/cool flares, flame pulse, smooth turns, near grating, barrel and edge tests. The packaged binary is 9d85f4d with SHA-256 `91feec621f9531b9ee9fc96b25b1340ce196e70f44691ec208b302fdb75251a3`. The package contains 46 files, 198484712 bytes. An isolated run of this binary repeated the measurements.

## Lighting, movement and accuracy

Both Vulkan and Direct3D 12 (32.0.16.2140) passed the longer anchor suite with the package. Across the nine yaw, pitch and walking routes in slots 3, 4, 6 and 7 the highest back-projected center error was 0.2008 world units in slot 7, below the 0.4 test threshold. The trace rounds camera coordinates to whole GTE units. Slot 4 on both drivers had 47451 pixels with a mean drop greater than three codes from enabling the panel shadow test at +15. The repeated toggle test passed. Floor / barrel on slot 4 were 12.73 / 110.49 before, 24.72 / 116.00 at full beam and 12.73 / 110.49 after switch-off. The ladder fixture had 8626–15977 pixels more than eight levels darker than the control with flashlight shadows disabled. No changes over two codes in the stationary shadow comparison. Stereo switch peak 20301.

| Slot 4 long turn | +72 | +100 | +161 | +205 | +225 |
|---|---:|---:|---:|---:|---:|
| 30cc14e mean absolute RGB | 0.590 | 0.404 | 0 | 0 | 0 |
| 9d85f4d mean absolute RGB | 0.70178 | 0.70168 | 0.70163 | 0.70200 | 0.70184 |
| Vulkan pixels above 3 | 46592 | 46571 | 46572 | 46670 | 46612 |

D3D12 was within one pixel in those counts. The paired run also covered the return, motion through both slots, and F5 plus slots 1–7. The flame reflection in the x=530..754, y=420..499 rectangle adds RGB 12.74 / 4.91 / 0.18 at +27. The separate near grille remained clean. In slot 4 (same x, y=460..499) the amber reflection adds 10.96 / 6.92 / 1.48. The red mean is lower than the old 16.20 because part of the footprint is shadowed. Peak red contribution reaches 50. Neither slot changed any pixel inside the barrel ROI. Edge maximum was one. The fire deck mean and 95th percentile relative to the matte pass were 3.03 and 11.0.

A short turn alone showed a small regression in the screen-space centroid metric. In 15 matched frames under --mouse +20:34:5:0 and --mouse +70:34:-5:0 the grille moved about 302 pixels. The fixed 348 × 140 crop following the grille had a peak-to-peak horizontal offset of 5.64 pixels before and 8.94 after. That crop includes different pieces of floor as perspective changes, particularly with asymmetric shadows. An additional measurement tracks the same deck points by projecting a fixed grid from the first view through a homography fitted to optical flow. Across those 15 frames the centroid spanned 1.11 × 0.36 pixels before and 1.65 × 0.59 after in reference coordinates. Minimum inliers 63 and 66. Both measurements use red contribution over three codes. The long-turn disappearance is fixed on this route. Short-turn movement did not improve, and the estimator includes real changes in view, shadows, gun coverage and sampling.

A separate headless 7.8 run with the same 5× route plus --contrast-lighting and --trace-lighting exercised point-light maps. Initial parsing missed a space in the padded log tag. Recounting the original log using the exact tag found 423 / 287 / 169 / 70 selections for slots 0–3 and 2099 panel records. These are light sync records, not frame counts. The private lights78.py reproduces the corrected count. Static slot 5 used a point light, and slot 4 had no point-light cubes. F5, slots 2 and 5 produced no isolated panel or segment reflection at +27. The effect depends on suitable lighting and surfaces.

## Frame pacing and limits

Silent Vulkan window, 5× internal resolution, MSAA 4×, MMPX4, forced flashlight, modern lighting, full PGXP depth. Section 7.8, movement and firing, 940 frames, 939 flips, 1881 reported passes and 840488 reported draws on each pass through the benchmark. The renderer counters do not count every call inside the extra GPU passes. These are paced wall times, not GPU-only timestamps.

| Version | FPS | p95 interval (ms) | Max (ms) | Over 25 ms | Short audio queue | Dropped samples |
|---|---:|---:|---:|---:|---:|---:|
| 30cc14e first run | 59.943 | 18.395 | 25.356 | 1 | 0 | 0 |
| 30cc14e sequential comparison | 59.297 | 20.214 | 36.768 | 11 | 14 | 0 |
| 9d85f4d sequential comparison | 59.555 | 20.383 | 36.896 | 8 | 9 | 0 |

Repeated the baseline because the end of the first measurement could overlap shader compilation. The paired window runs were sequential without other game instances. Run-to-run variation exceeds the mean difference. Do not infer a speedup or a locked 60 FPS. The 95th percentile grew by 0.169 ms in the pair. Profile actual GPU time on slower hardware before raising the shadow budget.

The renderer still needs to see each painted panel before it can retain it. Static classification can miss a change outside the view. Dynamic occlusion uses submitted opaque geometry, including alpha cutouts. Missing off-screen occluders, glass, cache eviction and very close geometry inside the shadow near plane remain limitations. The contact pass only sees nearby screen surfaces. Its bounce alone was subtle (up to three codes in slot 3, two in slot 4). This does not establish full-scene global illumination, ray tracing or coverage across the campaign. Check longer moving routes through adjoining rooms, moving emissive objects, camera positions next to walls and non-USA material classification next.

## Evidence and cleanup

Private sibling directory `Reborn-radiance-checks-9d85f4d` holds 101 untouched PNGs, compare.html, CSV results, paired.py, lights78.py and SHA-256 manifest. From the repository root run `python -B ../Reborn-radiance-checks-9d85f4d/paired.py OLD_EXE NEW_EXE CUE STATES NEW_OUTPUT_DIRECTORY` to repeat the paired captures. Its extra old-build shadow and bounce controls are optional. The recorded controls use the new release. The comparison opens at +205, with a draggable divider. Verified PNGs, CSVs, relative links, the manifest and executable hash, and exercised the inline script against a DOM stub in Node 26.2.0 (eight tabs, 100 selections, shadow control and frame navigation). Private evidence was verified outside the scratch tree.

PC free bytes on entry C 24061231104, D 174218764288, E 42189717504. Before cleanup C 24030359552, D 174218764288, E 38567227392. Only the new ignored build-radiance directory is disposable. It contains generated local sources, compilation intermediates, staged runtime, intermediate shader revisions, test logs, captures and isolated profiles. No Steam Deck work. No changes to user profiles or saved games were required.

Resolved and checked the scratch root and every descendant for unexpected paths and reparse points. Rechecked the count and size before removing 1476 disposable files (3093657666 bytes). The scratch tree is absent and no test process remains. Reverified 117 evidence files including the manifest (279394064 bytes), the executable hash and the pre/post hashes of both local profiles' saves, previews, memory cards and settings. Final free bytes C 24030281728, D 174218764288, E 41665052672.
