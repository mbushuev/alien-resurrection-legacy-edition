# Lamp streaks, deck highlights and viewmodel coverage

27 December 2026 · Reborn Windows x64 · 79bb20e · private NTSC-U SLUS-00633

## Reproduction and diagnosis

The [optics pass](2026-12-27-optics.md) at a90ff85 showed blue bands from a large torch patch, amber lamps and flame, excessive haze on distant decks and an apparent shadow following the barrel. Repeated the six saved views using the current 6f1c414 private build. The flare on/off measurements reproduced the a90ff85 results. Fresh directories used process-local options, the local disc and read-only state input. No game assets were added to Git.

The 0.42 energy and 0.53 peak cutoffs picked up ordinary walls. A horizontal offset of ±0.215 in screen UV amplified narrow rows of warm lights. The rough reflection integrated nine distant taps at full weight. The baked sheen was strongest at glancing angles and had no range limit. The viewmodel replaced the normal buffer's Z with −1, punched a black cutout into the light pyramid and terminated both reflection searches. This produced a silhouette even with valid world geometry directly behind the weapon.

## Changes

* Require energy 0.78–0.96, peak 0.84–0.98 and a strong blue component relative to red and green. Reject extended patches by checking the coarse core and four neighbours. The half-width is 0.10 UV, with 17 weighted taps, a squared envelope, stronger compression and a softer blue tint. The menu switch still works independently of contrast. A clipped white centre in a hot flame can still produce a very weak response. These are image-space candidates, not an engine list of lamp objects.
* Fade contact, reflections and baked sheen from 0.60 to 1.95 times the lighting distance reference (480 game units times the camera scale). This corresponds to 288–936 units. Also attenuate the screen estimate as the view approaches a tangent. The rough lobe uses five taps with weights 5..1 divided by 15. The denominator stays fixed when geometry cuts the kernel short. Nearby direct GGX and the beam retain their previous intensity rules. The world receiver remains 384×240 per PSX page.
* Preserve world depth and normals through the viewmodel. Render the weapon to a separate 1152×720 R8 coverage buffer using the same projected positions and transparent cutout tests. The world receiver also records the original vertex-lit texture colour in a second 384×240 attachment. Substitute that colour behind the gun for the glow reduction so its highlights cannot turn into room lights. Block lens seeds from the gun, let reflection rays follow real world geometry, and mask the filtered contribution in the final display shader. A hidden surface uses guest colour, an approximation that excludes later particles and enhanced per-pixel shading. The coverage stage requires renderable, sampleable R8 on the host. Missing support produces a log warning.
* No change to caster classification was needed. A private provenance check tagged the camera-local GTE projection in a spare positive validity value, propagated through grid subdivision and counted vertices before submission. Across five traces (431 batches with world or weapon geometry), all 66174 marked vertex submissions were in the viewmodel and zero were eligible as shadow casters. Checked F5, slots 3 and 5, the slot 4 camera turn and the firing sequence. The scope is the traced weapon pass. This does not identify hypothetical untracked geometry outside the original camera hook.

## Measurements

19 paired Vulkan runs, 1280×720, Reborn lighting, 3× internal, 4× MSAA, MMPX4, mipmaps, 16× anisotropy, Lanczos, full PGXP depth and CPU tracking, 16:9 Russian UI. Load at field 800 and sample at +27 from F5 (47635) and slots 1–5 (68439, 71146, 75125, 83553 and 174896). Compare lens enabled with disabled, including seven matched slot 4 turn samples. Values below are maximum blue-channel addition in 8-bit output. No pixels exceeded 8 levels on these five new static pairs.

| Scene | Previous | New |
| --- | ---: | ---: |
| F5 ladder under the torch | 71 | 4 |
| 1 illuminated grille | 60 | 1 |
| 2 door | 15 | 0 |
| 3 flame | 63 | 7 |
| 4 amber lamps | 33 | 0 |
| 4 turn, maximum of seven | 53 | 0 |

An independent diagnostic shader injected two small equal-size lights and a broad white rectangle into the reduction. Peak raw flare values were 12 for cool white, 0 for warm and 1 for the large rectangle. Nonzero support on the central cool row spanned 246 of 1280 pixels. Red encoded weapon coverage and green positive world Z. In the lower centre-right test region all 26955 fully covered shotgun pixels in each of F5, 3 and 4 retained world depth. Slot 5 retained depth at all 23530 covered pistol pixels in the same region.

Compare slot 3 with and without specular at rows 396–510, columns 256–1023. Mean additional RGB fell from 20.659 to 5.030, p95 from 47.67 to 11.67. There were still 3585 pixels above 12, exceeding the existing 500-pixel flame highlight requirement. Over five turning samples (+27, 43, 59, 76 and 94), the distant screen strip fell from 24.25 to 2.91 in slot 3 and 7.99 to 1.11 in slot 4. Near strips changed from 17.42 to 11.55 and 8.99 to 8.50 respectively. These regions measure visible energy, not a proof of temporal stability on every surface.

In the 5× 2133×1200 full torch turn, 63 frames plus 63 shadow-disabled controls, the three ladder sign minima were 1246, 1351 and 1536 yellow samples. Largest front/side chroma steps were 0.00470 / 0.00877 (limit 0.03). Peak temporal second differences of the isolated shadow signal were 3.13/7.20, 0.17/0.29 and 0.49/2.30 display levels. The first side rose from 6.43 in the earlier report. Revisit this edge separately if it flickers in motion. Flashlight shadows still changed 9462 pixels above the F5 test threshold.

All paired game, eye, arms, lighting and A/V traces agreed. No dropped samples reported. With original lighting the flare toggle had no effect. Vulkan and D3D12 differed by at most 2 levels on F5 and 1 on slots 3, 4 and 5. SPIR-V, HLSL and MSL regenerated. Metal was not exercised.

## Alternatives, failures and frame time

The first trial removed the broad lobe and faded over 144–528 units. It cleared the haze but removed too much of the flame reflection (0.329 mean and zero pixels above 12). A depth diagnostic placed much of the mid deck at roughly 500–760 units. Simply blurring the finished gun introduced a bright rim. A fixed wall patch immediately above the barrels went from 14.89 mean before to 28.18 in this trial. The revised pass brought it to 13.98.

A second version copied the resolved page before drawing the weapon. This produced a usable reference, but added 743 full VRAM render passes to the stress route. Discarded it in favour of retaining the vertex-lit world during the existing receiver pass. Extra persistent scene colour and coverage storage is about 2.3 MiB for both pages before driver cycling. No additional full VRAM resolve is needed.

Windows 7.8 test, 940 fields from 2200 through 3139, 939 intervals, 5× internal resolution, 4× MSAA, full depth, forced torch and a silent live SDL output stream. Host work includes presentation waits. The initial comparison overlapped a separate interactive 6f1c414 session. Its readings cannot isolate the effect of the additional resolve. Kept the results for context and repeated the comparison in reverse order after that session ended.

| Version | FPS | p95 interval ms | Max interval ms | Gaps >25 ms | VRAM passes |
| --- | ---: | ---: | ---: | ---: | ---: |
| 6f1c414 first | 49.653 | 27.035 | 72.150 | 112 | 1881 |
| Rejected full resolve | 43.875 | 34.639 | 58.244 | 269 | 2624 |
| Dual target candidate | 59.641 | 17.136 | 20.608 | 0 | 1881 |
| 6f1c414 repeat | 59.466 | 17.213 | 23.740 | 0 | 1881 |
| Private 79bb20e release | 59.643 | 17.205 | 30.225 | 1 | 1881 |

All five recorded 840488 draws and zero reported dropped audio samples. The final package had five short queue margin intervals. One interval at field 2699 reached 30.225 ms, of which presentation accounted for 20.647 ms. There is no guarantee of a locked 60 FPS. More repeated runs with the same background load and GPU timestamps would be useful before attributing this outlier to any one pass.

The previous regression required 15 levels of blue even on the torch-lit wall and the orange lamp. It rejected the first trial as expected. The revised test enforces caps, includes positive checks with and without contrast, and checks for an excessive floor response and a bright rim. The first run omitted the tick in the new patch measurement. Passed 27 explicitly and reran the full measurement on the completed release captures. This only changes the Python test. The first diagnostic Ninja override unintentionally changed the compiler include path for all targets. Stopped the dedicated job and scoped the change to gpu_hw.c. The initial false-colour shader dropped an unused sampler during compilation. Preserved the ordinary calls on the other output channels and regenerated only the diagnostic header. Neither private diagnostic is part of the shipped renderer.

## Reproduction and retained material

Windows x64, Radeon 880M, Vulkan 26.11.2, Direct3D 12, MinGW GCC 16.1, SDL 3.4.18, CMake 3.31.6, Ninja 1.12.1, Python 3.10.11, NumPy, OpenCV, Pillow and Vulkan SDK 1.4.350.0 with SPIRV-Cross. Use the private USA recompiled build workflow from [the previous notes](2026-12-27-optics.md). The 79bb20e release has 46 files and a private EXE SHA-256 of D03DEB62BE73A525FAA6792EFB74979889781C5069C57F3D226E2BDB250A08DE.

```text
python -B tools/compile_shaders.py
python -B tools/validation/check_optics.py --exe EXE --cue CUE --states STATES --out NEW --driver vulkan --jobs 2
python -B tools/validation/check_optics.py --measure --out NEW
python -B tools/validation/check_light_walk.py EXE CUE STATES STAIRS --driver vulkan --scale 5 --jobs 2 rails depth
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES PERF 7.8 --window --modern --torch --full-depth
```

Local evidence in Reborn-optics-checks-79bb20e beside the repo includes the raw before/after PNGs, compare.html, optical measurements, timing tables, deck regions, ladder series, one synthetic control output and small probe scripts. Run private scripts from the repo root, using an empty build-beacon scratch tree. Pass a disposable Ninja build folder to proof.py or diag.py, copy out the diagnostic executable, then rebuild with regular Ninja. For provenance use check_optics.run on s0, s3, s5, pan plus the fired case in check_light_walk. For the diagnostic and D3D12 checks run s0, s3, s4, s5. The moving deck check uses check_light_walk.capture on slots 3 and 4 for 102 fields with `--mouse +28:54:4:0`, once with `--no-light-specular` and once without it. Use offsets 27, 43, 59, 76 and 94. The page uses unchanged output frames with the flare option enabled. Verified the image files and simulated all UI choices and slider positions under Node.

## PC storage and profiles

Started with C/D/E free bytes 24034254848 / 174218764288 / 32978956288. No Steam Deck work. Used local process arguments and explicit isolated save paths. No desktop inputs or system volume changes. The 24-file profile inventory changed only in the active Reborn config.ini. A separate interactive session used F2 and exited to desktop during this run. Its log shows the older 6f1c414, quick save enabled and intro enabled. Test runs used isolated output, quick save disabled and intro skipped. Kept the user's current lens_flares = false choice. States, cards and previews match the initial hashes.

Before cleanup verified the saved notes and 38 evidence hashes, including 23 PNGs outside scratch, checked the release executable and confirmed the test processes exited. The dedicated build-beacon tree contained 794 files totalling 1894443322 bytes of generated sources, redundant binaries, captures, diagnostics and full logs.

After checking the literal root, untracked inventory and absence of reparse points, removed this scratch tree and verified it absent. Final C/D/E free bytes 24005160960 / 174218764288 / 34711109632. No test settings, processes or inputs outstanding.
