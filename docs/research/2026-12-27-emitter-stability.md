# Local highlights and pulsing room lights

27 December 2026 · Reborn Windows x64 0.1.0-dev · NTSC-U SLUS-00633 · a2b0fa1 → ef5e74f

## Diagnosis and boundaries

The [screen-trace pass](2026-12-27-deck-reflections.md) made the entire deck look coated. It followed any bright fragment in view and could lose part of its footprint at a screen edge. A separate broad sheen derived from ordinary baked vertex colour compounded the effect. The yellow grille in slot 4 has no corresponding dynamic light in the captured list. Simply deleting the screen pass lost that fixture.

The large flashes were already present in saved frames before presentation. In 120 draws in the slot 3 probe the flame's reach collapsed from 3072 to 8 GTE units 32 times (384 and 1 in game units). Old 64-field captures had maximum consecutive changes in the deck patch of 22.3 levels with everything enabled except lens streaks, 30.4 with reflections disabled, 14.1 without the added room relight, 26.9 without modern lighting. A vertex bake that changes abruptly can leave whole parts of the scene on different sides of an influence boundary. Smoothing the final screen or just the extra specular response would still leave this in the underlying geometry. The player's configuration already had VSync enabled. These captures cannot diagnose physical scanout tearing.

## Implementation

* For a stationary, active, owned point or line effect in the US light pool (32 nodes of 56 bytes at 0x800B8AC8), filter the reach once per flip with rise 0.24 and release 0.045. Modulate target colour by the smaller of one and the current radius divided by the last smoothed reach. Ease RGB at 0.19 up and 0.085 down. The dim interval remains visible without instantly contracting a whole room to one unit. Radius-only experiments helped the fire, but tracking only effects with zero at +0x24 missed a white flasher. The final selector tests (flags & 6) == 2, valid reach, owner and active state. A changed owner, kind, position or skipped flip reprimes the filter. Detached flashes, player lamp, moving sources and deactivated nodes do not get an artificial tail. This is a heuristic specific to observed game data. Section changes and state restores invalidate history.
* Use the smoothed radius for the original BSP traversal at 8001D544, restore it immediately and temporarily supply radius and RGB to the point and line vertex routines (8001D0CC and 8001CD10) on their scratch copy at 1F800068. The renderer consumes the same filtered values. Original timers and persistent light controls stay intact. The game still animates the flame, monitors and other sprites. The legacy lighting path bypasses the wrappers.
* For dynamic lights evaluate a finite directional highlight in the material shader using the real light position, colour, geometric normal, material finish, room mask and available shadow visibility. Remove the broad baked sheen. A ray towards the light no longer needs its image inside the viewport. The reflection diagnostic switch removes the emitter lobe as well as painted-panel reflections. Existing GGX remains a separate response.
* For painted fixtures sample the decoded texture before MMPX. A compact bright patch (at least eight texels, 27/31 in one channel, 2.5–50% area, image at least 8×8) supplies its UV centroid and tint. Locate that point barycentrically on eligible opaque triangles, estimate world size from area, reject weak patches and keep up to 16 world positions. Refresh visible colours gradually, protect recently seen slots and fade a missing patch over 42 flips. Carry positions per PSX page. The 768×432 analytic pass uses receiver depth, normal and finish, followed by the existing small depth-aware filter and weapon coverage. No history of finished images and no screen marching.
* This pass intentionally limits reflections to light sources. Painted fixtures depend on the texture cache and observed geometry. They have approximate visibility, may misclassify bright paint and cannot infer a never-seen fixture or fully reconstruct occluders. After a longer absence the estimate fades. Real nodes also depend on the game keeping them active. No change to scanout, settings or save format.

## Reproduction on the PC

Windows x64, Radeon 880M AMD 26.11.2, SDL 3.4.18, GCC 16.1, Ninja 1.12.1, CMake 3.31.6, Python 3.10.11, Vulkan SDK 1.4.350.0 and SPIRV-Cross. Regenerate private game code after updating the wrap list. Do not reuse the previous generated directory. The private generator reported 1767 and 302 functions with 29 and 2 warnings respectively. Compile shaders with `python -B tools/compile_shaders.py`. Use `python -B tools/generate_local.py "<USA Track 1.bin>" build-mirror/filtered` and the release MinGW build from `tools/build_windows.ps1 -PrivateSources build-mirror/filtered` with the local SDL prefix and previous private presentation assets. The private runtime uses the existing FFmpeg helper. No generated game code, disc, states, screenshots or binary distribution in Git.

Local reproduction scripts in `../Reborn-emitter-checks-ef5e74f` assume the repository working directory, new output directories and Python with Pillow and NumPy. Use the same state set as the preceding report. F5 at 47635 and slots 1–5 at 68439, 71146, 75125, 83553 and 174896. Unless specified, saved-state captures used 1280×720, 16:9, 3×, 4× MSAA, MMPX4, mipmaps, 16× anisotropy, Lanczos, true colour, PGXP CPU/cull/depth and modern lighting. All simulated inputs were internal CLI events. Saves were loaded read-only with a separate working and save directory per process.

## Cross-level pulse survey

Run `scan.py <exe> <cue> <out>`, then `analyze.py <out>`. The reborn Vulkan 2× route probe selects sections on boot, drives forward from 2300, fires at 2890 and runs to 3140. Verify the last game record has the requested section. Parse pulse lines after guest record 2200 and compare only successive flip numbers for the same light mask. The raw and filtered series come from a single execution. Here each column is the largest absolute consecutive change over all matched nodes on the route. Colour is the largest change in any one channel. Raw constant-colour lights can show small filtered colour changes because reach dips are translated into dimming.

| Route | Adjacent pairs | Raw reach | Filtered reach | Raw colour | Filtered colour |
| --- | ---: | ---: | ---: | ---: | ---: |
| 1.1 | 939 | 383 | 84 | 0 | 47 |
| 2.1 | 939 | 86 | 7 | 254 | 47 |
| 3.1 | 939 | 86 | 7 | 254 | 47 |
| 5.1 | 939 | 50 | 6 | 42 | 9 |
| 6.1 | 939 | 86 | 7 | 254 | 43 |
| 7.8 | 922 | 256 | 12 | 0 | 14 |
| 7.9 | 79 | 64 | 3 | 0 | 14 |
| 8.1 | 528 | 5 | 3 | 0 | 2 |
| 9.1 | 939 | 50 | 6 | 42 | 9 |
| 12.1 | 1209 | 383 | 86 | 0 | 47 |

7.1, 8.4 and 11.1 completed with no qualifying pairs in this interval. Coverage is limited to 13 short routes.

For image evidence, run `near.py <exe> <cue> <out> 1.1 3.1 7.8 12.1`, then `fields.py <out>` for each build. Compare 48 consecutive 853×480 frames in each set. The largest mean absolute per-channel change is measured in x [0,848), y [96,336). The tile column takes the largest absolute change in any channel mean on a 16 by 8 grid. Movement and combat are included.

| Section and start | Mean change peak, old → new | Tile peak, old → new |
| --- | ---: | ---: |
| 1.1 at 2770 | 51.98 → 6.01 | 115.92 → 35.44 |
| 3.1 at 2200 | 47.92 → 6.70 | 158.76 → 68.98 |
| 7.8 at 2810 | 14.19 → 13.66 | 73.41 → 73.41 |
| 12.1 at 2470 | 5.62 → 5.34 | 46.29 → 16.31 |

The first attempt at 2200 everywhere found almost no motion on three routes, so those captures were repeated closer to the lights. The largest 7.8 tile step at 2814 coincides with a diagonal projectile crossing the view. At 3.1 the screen in the console still animates sharply around 2230–2231. Disabling supplemental room lighting or room shadows with reflections off still gave tile peaks around 56 and 68. A residual change in an animated texture is expected. The final panel-cache adjustment protected recent entries and eased the colour of refreshed fixtures. The repeated near measurements were unchanged to the reported precision.

## Saved states and camera motion

Use `tools/validation/check_optics.py --exe <exe> --cue <cue> --states <profile> --out <new> --driver vulkan --jobs 2` and repeat with `--measure --out <new>`. All 22 Vulkan cases passed, including a new 28-frame sequence that bounds jumps on the post and deck while requiring movement in the post and core. Replaced the previous minimum for a broad painted sheen with local warm highlights, dark near-grating and barrel controls. The 3× F5, 3, 4 and 5 spot checks in Direct3D 12 differed by at most 2, 1, 1 and 1 levels respectively from Vulkan. The original lighting control gave identical frames with the flare toggle on and off. Lens-on minus lens-off blue maxima were 4 at F5, 7 at the flame and zero at the amber fixture, also zero in its seven paired pan samples. The shadow toggle changed 9469 pixels above eight levels by peak channel. These checks used the final sources before the version stamp was updated during packaging.

* On the broad specular control (slot 3, x [256,1024), y [396,511), all specular on minus off) mean / p95 fell from 19.4 / 48.0 to 2.3 / 8.3. The old measurement rewarded coating the entire floor. The new isolated local reflection under the flame (x [530,755), y [420,500)) adds RGB 12.36, 4.21, −0.39 on average. A small reduction in blue is possible because warmer pixels suppress some bloom in the composite. The nearer grate (x [450,720), y [570,635)) shows zero mean change. At the amber fixture (same x as the flame, y [460,500)) mean added RGB is 11.43, 7.94, 1.87. The two sampled gun interiors have no change.
* Run `sequence.py <exe> <cue> <profile> <out> flat3 flatplain3 turn4 turnplain4 turn3 turnplain3` on each package, then `temporal.py <out>` and `turn.py <out>`. Additional diagnostic tasks are flatbase3 and flatroom3. Lens disabled, with and without reflections, 64 consecutive fields at +18…81 and 33 turn samples every four fields at +24…152. The initial longer capture exceeded the CLI shot limit, so only 64 contiguous samples are used. Redo just the four turn tasks with `pitch.py` for vertical input. These runs use the packaged executables.
* Slot 3 maximum adjacent mean RGB steps on the post and deck fell from 27.27 and 22.3 to 2.11 and 3.58. Core variation remained 10.06 peak to trough with a 2.74 maximum step. No frame reuse or sprite averaging. The change is deliberately visible on isolated short white pulses. On 1.1 at 2770–2817 the mean in the comparison region falls from 36.1 to 27.4 and peak mean from 84.5 to 33.6. On 3.1 the mean rises from 46.4 to 49.6. These samples include motion.
* Turn metrics use a screen-fixed crop x [175,1030), y [380,638) and positive red differences between full and no-reflections. They include entry and exit of a highlight and are not motion-compensated. At +48 on the downward look the ceiling source has left the view but the warm highlight remains on the grate. In this example the old effect had mostly disappeared. The brighter amber footprint makes the maximum change in that crop larger during the turn. This test cannot establish continuity at every occlusion.

| Rotation / slot | Mean positive red, old → new | Peak step, old → new |
| --- | ---: | ---: |
| Yaw 3 | 5.265 → 0.856 | 2.726 → 0.594 |
| Pitch 3 | 2.032 → 0.387 | 4.354 → 0.910 |
| Yaw 4 | 0.224 → 0.798 | 0.192 → 0.950 |
| Pitch 4 | 0.152 → 0.737 | 0.240 → 1.062 |

At F5, run `tools/validation/check_light_walk.py <exe> <cue> <profile> build-mirror/ladder --driver vulkan --scale 5 --jobs 2 rails depth`, then `rails.py`. 126 images across three turn segments, with and without flashlight shadows. Minimum yellow counts were 1247, 1348 and 1536. Front/side chroma step stayed below 0.009 (limit 0.03). Peak absolute second differences of the two shadow signals were 3.12 and 7.23 in the first segment, 0.11 and 0.24 in the second, 0.51 and 2.24 in the third.

## Frame pacing

Use `tools/validation/check_frame_time.py <exe> <cue> <package/textures> <out> 7.8 --modern --torch --window --full-depth`. Silent SDL window on the 120 Hz desktop, Vulkan VSync confirmed in both logs, forced torch, modern controls and lighting, 5× internal (5120×2560 VRAM), 4× MSAA, MMPX4 and full PGXP depth. Guest 2200 through 3139, 939 flip intervals each. Separate processes run sequentially, old then new and reversed. Time is end-to-end paced presentation, including other work on the PC. A short queue is an estimate based on snapshots.

| Build | FPS | p95 ms | Peak ms | Over 25 ms | Short queue intervals |
| --- | ---: | ---: | ---: | ---: | ---: |
| a2b0fa1 | 59.386 | 18.019 | 22.435 | 0 | 21 |
| ef5e74f | 58.925 | 20.244 | 24.998 | 0 | 45 |
| ef5e74f repeat | 58.999 | 19.227 | 23.448 | 0 | 40 |
| a2b0fa1 repeat | 59.061 | 19.397 | 34.029 | 3 | 30 |

No dropped samples were logged. The two-run mean is 58.96 vs 59.22 FPS previously. The first pair showed a slower tail, the reverse pair had similar p95. Short queue estimates are higher on both new runs. Work clustered around 2700–2799 during combat. Profile that interval on GPU before expanding the effect budget. These runs cannot establish a locked 60 FPS or rule out display tearing. Test more extreme camera motion, long absences, different aspect ratios, additional hardware and rare signal patterns before extending this beyond US light nodes.

## Evidence and session record

Private package `../AlienResurrectionReborn-0.1.0-dev-ef5e74f-windows-x64-private`, 46 files, 194219717 bytes. Executable SHA-256 `BB9D68B556544329641D0425AEE7F2AFF9F6170ABAE03A3487DEAA0C5A5E1C54`. Saved-state motion and timing use this package. The pre-stamp executable (version reported as 2539d62, same edited render sources) was used for the optical matrix, backend checks, short routes and scene comparisons. The earlier baseline comes from the a2b0fa1 private package and its archived static controls. The 2× near runs used single-sample rendering, texture cache without MMPX enlargement. The full 3× and 5× controls used 4× MSAA and MMPX4. No physical display testing or remote device.

The neighbouring `Reborn-emitter-checks-ef5e74f` contains an offline comparison with 16 paired views, individual frames, per-flip input and response data, CSVs, a SHA-256 manifest and the reproduction scripts. Node checked all 32 image targets, slider movement and endpoints. The viewer stays manual because the old captures include abrupt flashes. Output label `oldseq` denotes the first 2200 start (`compare.py`), `closeold` the three closer baseline sections, `checked` all four repeated with final sources. Diagnostic `probe3` used 3.1_native and 3.1_shade as near.py arguments in an intermediate build. The campaign parser initially took the wrong game-log field for the level and stopped on its assertion. Corrected the index, reprocessed the complete logs and checked the final section of each. Early reads of incomplete captures or CSVs were excluded. The scan helper's initial printed counter compared unrelated colour channels and was corrected before the final run. All statistics in the table come from the separate per-mask analysis.

Temporary data used the newly created repository-local `build-mirror` only. Free bytes on C/D/E were 23991828480 / 174218764288 / 34298769408 at entry and 24230735872 / 174218764288 / 29341159424 before cleanup. The disposable tree contained 3191 files, 6662147786 bytes, no tracked files and no reparse points. It includes the older generated code, the regenerated build tree, diagnostic shader and light probes, private test outputs and duplicate package. The shipped package and retained evidence live outside this tree. User configuration, controllers, saves, other local builds and the unrelated review draft are excluded from cleanup.

Verified cleanup on the PC. The scratch directory is absent, no test process remains and the 24 profile file hashes still match (states, previews, memory cards and configuration). Re-read all 71 evidence hashes including 39 original PNGs, the main CSV row counts, this report and the private executable hash after removal. Free bytes on C/D/E were 24229601280 / 174218764288 / 36017754112 at the final check. These are whole-volume readings shared with other workloads.
