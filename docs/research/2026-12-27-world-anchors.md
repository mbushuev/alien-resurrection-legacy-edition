# World-space light anchors and flashlight response, 27 December 2026

Windows x64, Reborn 0.1.0-dev. Compared the private c250c62 build with 30cc14e on the same SLUS-00633 disc. Source started at 820bd7e. The 30cc14e packaged executable has SHA-256 `1665bff08386c5f208dc3e6f18cd635f6f166eec1ffc7bc3557b9df7ce43a5b4`. Its sibling folder `Reborn-lumen-checks-30cc14e` contains compare.html with paired frame controls, a replay script and the measurements. All captures, game content and saves stay local.

## Why the floor slid

The guest applies pixel aspect in its camera transform. Measured axis scales were about 8, 6.4 and 8. Transposing the matrix and dividing by 64 projected a camera-dependent component of world position into the cached position of a painted panel. On slot 4, a fixed overhead emitter appeared to change height by 90.6 world units during a yaw. The error also affected the BSP lookup for room lights.

- Invert the measured 3 by 3 matrix and its translation. Preserve the raster basis for depth reconstruction and shadow projection. For light distances, segment closest points and reflection rays, undo the Y compression and use the inverse transpose for the normal. For the USA view, use the same +256 optical pivot as the camera tracker. The weapon has a separate projection.
- Compute the emitter extent in uniform units. Keep a static anchor across sub-1.5-unit jitter and let unobserved panels fade over a 96-flip lifetime. Level changes and state restores invalidate history. Blend the projected pool of light with a narrower angle-dependent highlight. When the source is behind the reflected ray, the local footprint can still contribute.
- Test nine routes from slots 3, 4, 6 and 7. Use the actual camera basis and the panel centers sent to the shader. Solve back to world coordinates independently and track the closest fixture to the first one. Each turn has 87 sampled flips and each walk has 100. The previous binary predates the basis trace, so the baseline here is a rebuild of 820bd7e with only the camera log added before the old inverse. Its basis had three fractional digits. The final trace uses six. Both round camera-space panel coordinates to integer GTE units. Measured maxima are in world units.

| Slot | Turn before / after | Walk before / after |
|---|---:|---:|
| 3 | 65.26 / 0.163 | 51.34 / 0.186 |
| 4 | 91.74 / 0.145 | 5.42 / 0.147 |
| 6 | 15.88 / 0.143 | 37.03 / 0.140 |
| 7 | 169.95 / 0.201 | 46.33 / 0.179 |

The upward pitch on 4 lost the initial fixture in the old cache. The nearest remaining candidate was up to 1397 units away, so that number cannot be read as motion of a single lamp. The new maximum was 0.139. An intermediate 1× run also stayed within 0.21 units. The final checks used 3×.

### Screen measurements

Use two renders per build on slot 4, with and without reflections. A mouse sweep at +20 for 34 frames at +5, then +70 for 34 at −5, moves the grille about 302 pixels across a 1280×720 capture. The private paired.py script tracks grille features on frames with reflections off, fits an affine transform, then measures the centroid of the red contribution above 3 code values in a moving 348×140 window. Across 15 samples the largest change in the offset from the grille fell from **48.34 to 5.33 px**. Vertical drift fell from 43.32 to 0.49 px. Both ends of the new sweep matched within 0.05 px. The last figure measures return to the same pose. The estimator includes changes in perspective, off-axis falloff and registration error. The most oblique new sample had 15 inliers. Walking changes the view vector and should move the narrow highlight.

## Torch

The switch action succeeded immediately. The native light takes 64 updates to reach full charge and can remain in the pool as a detached point for another 128. Use the accepted on/off bit and lamp pointer to drive a display-only envelope once per flip, ten to rise and six to fall (about 167 and 100 ms at 60 Hz). Repeated switches reverse from the current level. On a load, seed the active beam from guest charge. No saved field, battery update or sound sample changed. An initial lamp intensity of 2.30 became 1.46 at full output. Narrower spill and a brightness-dependent shoulder preserve texture detail. The 3300-unit range and shadow map are unchanged. The global halo gain no longer follows the torch.

An early build still left the shotgun bright after the deck went dark. The mean RGB value in the barrel patch rose from 110.49 to 176.67 even after switch-off. Suppressing color or the active flag in the vertex scratch copy and masking the 8001D4AC traversal had no effect. A temporary probe at 8002118C isolated the separate ranking of three nearby lights. The final USA wrapper at 8002115C masks only the identified flashlight nodes during that read-only selection, then restores every active byte. Regenerate the private sources with the new override list when building from an older checkout.

| Slot 4 at +14 / +71 / +95 | Off | On | Off again |
|---|---:|---:|---:|
| Floor strip | 14.31 | 26.48 | 14.31 |
| Shotgun | 110.49 | 116.00 | 110.49 |

The automated rapid sequence at +19, +25, +30, +52 reversed a partially charged beam and reached zero after the final press. The 5× sequence measured gray means of 28.114 before, 32.746 on and 28.092 after. Peak stereo sample 20301. At the ladder, 8541–15849 pixels darkened by more than eight levels due to the shadow. Between stationary offsets +100 and +126 no shadow delta changed by more than two.

Across slots 1–7, compare each unforced shot at +27 with a forced full beam. The initial prototype was dim at medium range (center gain 35.9 on slot 5). Increased the core and its throw before the final build. Average RGB gains on 0–255 went from 33.32 to 15.78 near center, 42.28 to 20.06 at intermediate radius and 9.72 to 2.61 beyond radius 0.4. Bright lifted pixels (mean above 180, increase above 30) fell from 42108 to 7040 across the seven captures. This measures brightness, not clipped pixels or display nits. F5 already had the torch on and is excluded from that average.

## OLED target and optical checks

The reference was the supplied preset from the local oled_lighting_lab.html. Constants in oled.glsl are black 0.48, AO 0.55, cool 0.08, emissive 1.8, bloom 0.10, shafts 0.30, reflection 0.58, specular 0.60, exposure 1.04, grain 0.016 and vignette 0.26. The lab's hud=false disables a screenshot corner mask. The live HD overlay is drawn separately and remains available.

The contrast path mixes the film curve with the existing display-referred image to preserve near-black detail. Material terms, localized air scattering and reflected light run in the engine, avoiding the screen-locked streaks in the lab. Dither is fixed and bounded. This is a visual adaptation for SDR output, with no change to the OS display configuration. It does not enable HDR or replicate a specific monitor calibration.

The first optics run detected a small negative contribution from grading an added flare. Moved additive flare after the curve. The next run flagged 34 single-code channel differences at the diagonal gun boundary. Pixel inspection placed the changes at x=968–974, y=585–589, on the MSAA transition and the dark deck above the barrel. Expanded the zero-tolerance interior patch to 60×45 and checked the 10-pixel edge separately with a one-code tolerance. The rerun and the regenerated build passed all 22 check_optics cases. The native-lighting pair matched exactly. Fire and amber remained warm and the near grating did not acquire a second flame.

## Reproduce

Windows PC only. The Vulkan log selected the NVIDIA GeForce RTX 5070 Ti Laptop GPU, NVIDIA 621.40. SDK 1.4.350.0 with glslc and SPIRV-Cross, GCC 16.1, Ninja 1.12.1, CMake 3.31.6, SDL 3.4.18, Python 3.10.11, NumPy 2.2.6, OpenCV 5.0.0, Pillow 12.3.0. Generate sources from the local raw USA track with tools/generate_local.py (1767 + 302 functions, 29 + 2 warnings). Regenerate shaders_gen.h via tools/compile_shaders.py. Use tools/build_windows.ps1 with the local SDL prefix, regenerated private sources and previous private assets. Staging also kept the existing ffmpeg binary, its license, media notes and private splash. Nothing from the disc goes into Git.

The isolated headless runs used the modern profile with Russian text, 16:9, 3×, MSAA 4×, MMPX 4×, mipmaps, 16× anisotropy, Lanczos, true color, HD textures, PGXP CPU, culling and full depth. State HOST ticks were 47635 for F5 and 68439, 71146, 75125, 83553, 174896, 91549 and 98050 for slots 1 through 7. The ladder test also uses the older private arrow state at 19799. The older 41536 blood fixture was unavailable. The updated switch test supports either that state or the 83553 grille and reads the saved time. Each destination below must be fresh. Set the variables to the corresponding absolute local paths and run from the repository.

```powershell
python -B tools/validation/check_light_anchors.py $exe $cue $states $anchors
python -B tools/validation/check_light_anchors.py $exe $cue $states $d3d --driver direct3d12
python -B tools/validation/check_optics.py --exe $exe --cue $cue --states $states --out $optics --driver vulkan --jobs 2
python -B tools/validation/check_lighting.py $exe $cue $textures $ladder "$states/slot-04.state" $arrow
python -B "$evidence/paired.py" $oldExe $exe $cue $states $pairs
python -B tools/validation/check_frame_time.py $exe $cue $textures $timing 7.8 --modern --torch --window --full-depth
```

The previous test for a 200-field ramp is obsolete. The switch test now checks the trace after each accepted action, six-field release, rendered brightness and audio. Captures used private working directories and the scripted guest inputs. No operating-system key injection, changes to the user profile or OS audio adjustments were needed.

Rechecked all nine routes and both switch sequences with the packaged build on Direct3D 12 (same GPU, driver 32.0.16.2140). The anchor maxima and floor / barrel measurements matched Vulkan to the printed precision. The optical suite and timing test used Vulkan. On the original release, the slot 4 switch-off and F5 release reached zero at updates 121 and 109 respectively. Both reached zero on update 6 in 30cc14e.

## Frame pacing and limits

Ran the silent 60 Hz window benchmark on section 7.8 with the packaged builds sequentially. 5× internal resolution, Vulkan, MSAA 4×, full PGXP depth, modern lighting and forced torch. Both samples have 940 frames, 939 flips, 1881 passes and 840488 draws. Counts are for this path only.

| Build | FPS | Interval p95 | Longest interval | Intervals over 25 ms | Dropped samples |
|---|---:|---:|---:|---:|---:|
| c250c62 | 59.244 | 20.615 ms | 35.889 ms | 12 | 0 |
| 30cc14e | 59.373 | 20.446 ms | 35.594 ms | 11 | 0 |

These are single runs with pacing included. The difference is too small to claim a speedup. Short audio queue warning counts were 18 and 16. There is still frame-time variation and no evidence of a universal 60 FPS lock. Profile late frames separately from present waits if these remain noticeable.

The fixture cache still has 16 slots and learns painted lights from visible geometry. Long occlusions, new rooms and cache eviction can still change their contribution. Light footprints approximate extended emitters. Moving specular highlights depend on surface normal, material and viewpoint. These checks cover selected USA scenes. They do not measure display input lag or establish correct material response across the whole campaign. Check longer turns beyond the cache lifetime, bright wet materials and non-USA camera offsets next.

## Evidence and cleanup

PC free bytes at entry C 24131244032, D 174218764288, E 35442057216. The private evidence folder contains 104 original PNGs, compare.html, data tables, paired.py, the baseline logging fragment and a hash manifest. Verified PNGs, links for eight scenarios including all frame selections, CSV rows and file hashes outside the scratch tree. All test sessions have ended. The only disposable tree is the newly created ignored build-lumen with generated sources, isolated captures, test audio, logs, build products, intermediate diagnostics and staging. No Steam Deck work was needed.

After checking the resolved path, rejecting links and rechecking the file count and byte total, removed 1425 disposable files (2794088590 bytes). Confirmed the tree is absent and no test process remained. Verified 117 private evidence files including the manifest (287685763 bytes), the packaged executable hash and the pre/post hashes of both local profiles' saves, previews, memory cards and settings. Final free bytes C 24064008192, D 174218764288, E 42189897728.
