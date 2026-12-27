# Restoring sharp, coloured reflections on the deck

27 December 2026 · Reborn Windows x64 0.1.0-dev · NTSC-U SLUS-00633

## What changed

The [79bb20e fix](2026-12-27-lens-deck-weapon.md) had good reasons to suppress repeated highlights and protect the weapon. It also gated grazing reflections together with contact lighting, integrated light from a small blurred image and multiplied the result by the brightness and chroma masks of the painted receiver. In the fire scene most of the reflection had already faded by the time the ray met the flame. An isolated material, depth and hit probe placed the deck at roughly 1056, 864, 684 and 552 game units on image rows 394, 420, 460 and 500. The opaque wall behind the flame was around 1525–1620. Depth is estimated from a quantized diagnostic channel.

The new path separates the effects.

* Rasterize both world pages at 768×480, including linear view depth, material normal and the surface behind the gun. Keep the weapon coverage at 1152×720. Use a wider cached albedo footprint for finish while keeping alpha coverage exact. Geometry stays nearest-sampled to avoid fictitious surfaces across silhouettes. Correct the ray origin to its position on the plane within the texel.
* Trace at 768×432 in reciprocal depth with 16 samples, a static interleaved gradient offset, three bisections and an interpolated crossing. Reject discontinuous foreground hits. Compute a single normalized footprint from the 384×216 and 192×108 radiance levels around that hit. Vary only the soft tap spacing and the interior march samples, with no frame counter. The separate five-step accumulation is gone. It repeated every bright strip even when an intermediate surface was unrelated to the emitter.
* Fade the reflected lobe over 1.6–4.0 times the scene fog start (768–1920 for 480). Only the near-parallel 0.015–0.06 cosine range is suppressed. A grazing response, texture finish and a shared RGB shoulder limit the return. The 384×216 contact and lens pass keeps its earlier short range, paint protection and independent switch.
* One 3×3 depth-weighted pass filters the half-float RGB and view-Z result into a linearly sampled colour texture. An invalid receiver contributes no weight. A ray miss on the same surface contributes black. Composite after contact, halo and lens, before HD overlays. A soft shoulder uses remaining headroom. There is no relief or saturation multiplier on the reflected term. Apply weapon coverage at the destination. Skip tracing with original lighting, contrast disabled, unavailable receiver, movies, menus, or disabled specular. The diagnostic `--no-reflections` keeps direct specular enabled.
* Two additional fullscreen draws per eligible view. The nominal extra allocated texture memory for both receiver pages and the two reflection targets is about 12.2 MiB before driver overhead and cycling. No history buffer or per-frame CPU readback.

## Reproduction

Windows x64, Radeon 880M, Vulkan and Direct3D 12. GCC 16.1, Ninja 1.12.1, CMake 3.31.6, SDL 3.4.18, Vulkan SDK 1.4.350.0 and SPIRV-Cross, Python 3.10.11. Base 889d56e with the same renderer as 79bb20e. Regenerate the embedded SPIR-V, HLSL and MSL via `python -B tools/compile_shaders.py`. Use the local USA track and `tools/generate_local.py`, Release recompiled build, existing private presentation assets and `tools/build_windows.ps1`. No game data or captures in Git.

Use a new private output path for each run. The state directory contains F5 and slots 1–5 at fields 47635, 68439, 71146, 75125, 83553 and 174896. The harness loads the state at field 800 with isolated writes. Frame +27 uses 1280×720, 16:9 Russian UI, modern profile, 3× PGXP CPU and full depth, 4× MSAA, MMPX4, mipmaps, 16× anisotropy and Lanczos.

```powershell
python -B tools/validation/check_optics.py --exe $exe --cue $cue --states $states --out $shots --driver vulkan --jobs 2
python -B tools/validation/check_optics.py --measure --out $shots
python -B tools/validation/check_light_walk.py $exe $cue $states $walk --driver vulkan --scale 5 --jobs 2 rails depth
python -B tools/validation/check_frame_time.py $exe $cue $textures $timing 7.8 --modern --torch --window --full-depth
```

For movement, call `check_light_walk.capture` for slots 3 and 4, length 64, offsets 26–51, `--no-lens-flares --mouse +28:24:2:0`. Pair each with the same input and `--no-light-specular`. Repeat with only `--no-reflections` in the new build to isolate the new term. Use the retained measurement scripts and CSVs. The specular comparison includes direct highlights and the older sheen. It cannot isolate SSR on its own.

## Iterations and controls

The old cap of 9 mean and 19 p95 in the optics test excluded visible reflections. It was replaced by a two-sided range plus independent checks of continuity, near-grid duplicates, amber chroma and weapon coverage. All checks use fixed windows at 1280×720. The historical deck rectangle is x [256,1024), y [396,511). Statistics use the pixel mean of the three channel differences in 8-bit output.

* First isolated trace produced 18.0 mean and 49.0 p95. A wider material footprint gave 19.5 and 51.7. Stronger colour gain with a raised minimum coating gave 22.5 and 62.0 but the side post picked up a conspicuous white patch. The flame contribution on the post was 42.5 in x [1140,1220), y [266,322).
* Reducing rough-surface reflectivity recovered 20.85 and 57.33. The first full run failed the new row continuity check. Direct multiplication by the remaining brightness of each pixel inverted the grille pattern in the reflected term. Its maximum absolute second row difference was 19.80 in x [540,730), y [380,440). Texture contrast under the flame (standard deviation of mean RGB, rows 390–419) fell from 17.56 to 12.00.
* Keeping the test fixed and using a soft shoulder gave 9.33 for the row metric, 16.24 for texture contrast and 19.2 on the post. These measure this particular texture and camera. They are not a general shimmer score.

## Static checks and display reference

The 21 Vulkan cases passed, also after re-reading the captures. The flashlight wall, white fire and amber fixture have blue streak maxima of 4, 7 and 0 in the new output. The seven paired amber turn samples retained no visible blue streak. At the sampled original-lighting control, the two lens toggle states match exactly. The flashlight-shadow toggle still changes 9458 pixels by more than eight levels. The original lighting control compares the switch within this build.

| Build | Mean specular contribution | 95th percentile |
| --- | ---: | ---: |
| 6f1c414 | 20.7 | 47.7 |
| 79bb20e | 5.0 | 11.7 |
| a2b0fa1 | 19.4 | 48.0 |

On a2b0fa1 the isolated SSR mean directly under the flame is 32.15. On the nearer grate at x [540,730), y [490,580) it is zero. In slot 4, x [530,755), y [520,560), mean added RGB is 3.95, 2.71, 0.95 across the whole patch, including dark pixels. The two barrel interiors at x [925,975), y [585,630) in slots 3 and 4 have zero change. These controls do not certify every weapon pose. Comparing F5, slots 3, 4 and 5, maximum absolute Vulkan vs D3D12 differences were respectively 2, 1, 1 and 1. Metal was generated only.

Read the neighbouring `arle-proto/oled_lighting_lab/oled_lighting_lab.html` and compared its supplied lossless preview frames for slots 3 and 4. Use the Isolation preset as a visual reference. The recorded controls are black 0.95, AO 0.88, cool 0.14, emissive 1.45, bloom 0.58, shafts 0.32, reflections 0.42, specular 0.65, exposure 1.06, grain 0.015, vignette 0.24, HUD protected. Its five screen offsets and approximate weapon exclusion are unsuitable for moving geometry. Its simulated HDR and ACES curve are displayed in SDR. There was no physical OLED measurement, monitor change or HDR output change.

| Patch | Lab preview | 79bb20e | a2b0fa1 |
| --- | ---: | ---: | ---: |
| Slot 4 unlit corner | 1 | 2 | 2 |
| Slot 4 amber source | 116 | 95 | 95 |
| Slot 3 flame edge | 178 | 107 | 107 |
| Slot 3 fire core | 248 | 255 | 255 |
| Slot 3 under flame | 144 | 84 | 117 |

Medians of display code values weighted by 0.2126, 0.7152 and 0.0722, in the range 0–255. See `reference.csv` for coordinates, percentiles and clipping. These digital references do not measure luminance in nits. The flame core is already clipped in the game input to the optics pass. Revisit highlight roll-off and bloom upstream of clipping in a separate pass with display measurements. Global exposure and the user's monitor and profile settings are unchanged.

## Camera turn and ladder

The paired movement runs use 26 consecutive frames for each slot. `probes/turn.py` reproduces the pairs in fresh directories. The two independent captures of each enabled frame in the packaged version matched byte for byte across all 52 frames. This establishes determinism on this device. It cannot rule out every kind of motion aliasing.

| Slot 3, lens off | Average deck delta | Mean of per-frame p95 | Largest step of deck mean | Average near-grid row curvature |
| --- | ---: | ---: | ---: | ---: |
| 6f1c414 | 22.26 | 52.15 | 4.94 | 1.26 |
| 79bb20e | 4.96 | 11.86 | 0.15 | 0.34 |
| a2b0fa1 | 19.95 | 50.85 | 0.90 | 0.27 |
| a2b0fa1, SSR alone | 15.98 | 49.15 | 0.70 | 0.00 |

The steps represent a fixed screen region across a moving camera and animated flame. Both change its content. Row curvature averages the absolute second difference of the mean signal across neighbouring rows on the near grating. The isolated near-grating contribution never exceeded 0.011 on average in any frame. The isolated barrel interior peak stayed zero for both slots throughout the turn. Slot 4 mean isolated RGB over x [460,755), y [520,560) was 3.04, 2.08, 0.73.

On F5, 5× internal resolution, forced light with and without flashlight shadows, paired 63 frames each. The minimum yellow counts across three windows were 1246, 1348 and 1536. The maximum measured front or side chroma step was 0.00878 (limit 0.03). Max second differences of the two shadow signals were 3.09 and 7.20. No disappearance of the tracked yellow insert in this run.

## Timings and scope

Ran the silent Vulkan window on 7.8 with the forced light, modern lighting and controls, 16:9, 5× internal, 4× MSAA, full PGXP depth and the settings in `check_frame_time.py`. Each sample covers guest fields 2200 through 3139 with 939 flip intervals. Driver 26.11.2. These are end-to-end paced runs and do not measure GPU time directly. Both comparisons ran sequentially in opposite order. No dropped audio samples were recorded.

| Run | FPS | p95 interval ms | Max interval ms | Intervals over 25 ms |
| --- | ---: | ---: | ---: | ---: |
| 79bb20e first | 59.378 | 18.008 | 26.083 | 1 |
| New shaders before packaging | 59.223 | 17.818 | 37.124 | 6 |
| a2b0fa1 packaged | 59.671 | 17.144 | 20.608 | 0 |
| 79bb20e repeat | 59.689 | 17.150 | 20.476 | 0 |

Final paired throughput differs by 0.018 FPS, smaller than the variation between runs. Keep the 37 ms outlier on record. Stable 60 throughout the campaign is unproven. A later GPU timing pass should separate receiver raster, intersections and resolve in a heavier firefight.

## Evidence and bounds

Private Windows package `AlienResurrectionReborn-0.1.0-dev-a2b0fa1-windows-x64-private` next to the repository, 46 files and 194215621 bytes. Executable SHA-256 `8068D074E3686640B44DF5B954F657AE17C8A4DA517BDAF65D4800490D2FD7AB`. Neighbouring `Reborn-reflection-checks-a2b0fa1` contains the offline six-scene comparison, the two lab previews, selected unmodified captures, reports, scripts and SHA-256 manifest. The comparison uses lens-on pairs by default. Motion isolates reflections with lens disabled. Node checked scene selection, reference fallbacks, both endpoints and slider. The private probe `diag.py` expects the earlier 79bb20e shaders and a disposable configured Ninja tree. Only run it in a fresh test directory. Other measurement scripts use the repository as the working directory. Recreate the input folders using the steps above. Captures used solely for intermediate diagnosis and generated source were cleaned after recording the results.

Off-screen emitters and occluded backsides cannot be inferred. Particles use the visible radiance at an opaque depth hit. These are approximate reflections of translucent flames. Material classification relies on the existing texture and flags. No camera history was added to hide edge loss. Evaluate very steep pitches, non-wide aspect ratios and other GPUs separately. A texture that remains striped with `--no-reflections` may be a base texture or direct sheen issue. Renderer changes apply to the existing contrast lighting path. No new persistent option is required.

## Session record

PC only. Free bytes on C, D and E at entry were 23977279488, 174218764288 and 36762492928. Before cleanup they were 23989653504, 174218764288 and 30958686208. Scratch root `build-mirror` is inside the working tree and was created exclusively for this run. Attempts to read a few frames and CSVs before the capture workers closed their files were inconclusive. The completed data were checked again. The superseded candidate failed the continuity gate as described above. All scripted inputs were process-local. Existing private states were read without changing the user profile. The test did not require a separate disc copy or a remote device.

After cleanup the verified scratch tree (1276 files, 3338385596 bytes) was absent. All test processes exited. The same 24 profile file hashes matched before and after, including states, previews, memory cards and configuration. Verified all 49 evidence hashes, 33 PNGs, CSV row counts and the packaged executable outside the scratch tree. Free bytes after cleanup were 23988613120, 174218764288 and 34308489216 on C, D and E. These are whole-volume readings shared with other workloads.
