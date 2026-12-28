# Temporal stability and moving reflections, 28 December 2026

Windows PC, USA disc, 61912f7 reference, Radeon 880M. Initial C/D/E free bytes 24079949824 / 174218764288 / 40497176576. No Deck. Fresh ignored build-dynpt directory with copies of ten Reborn saves, script-only input, generated Release code, isolated profiles, logs and images. User's updated slot 1 is at tick 196370. Vulkan 5x 16:9 4x MSAA MMPX4 16x AF mipmaps Lanczos full PGXP, modern lighting. Work is separate from the previous PT report.

A first isolation run used an unsupported --no-contact-shadows switch. Re-ran using --no-light-bounce. The stripe peak (column Fourier bin 100 in a central 1600x800 crop, adjacent frame difference) reached 0.605 codes with PT, 0.541 local RT and 0.657 without reflections, but 0.092 without shadows. The input save has a large brightness change around +30 even in the raster control. Do not treat raw changes in that interval as static pixel noise. Evaluate later stationary frames separately.

## Test method and initial changes

The private reference is ../AlienResurrectionReborn-0.1.0-dev-61912f7-windows-x64-private. Build with GCC 16.1, SDL 3.4.18, CMake 3.31.6, Ninja, tools/generate_local.py, tools/compile_shaders.py and the standard private Release script. Use tools/validation/check_frame_time.py EXE CUE TEXTURES OUT 7.8 --modern --torch --window --full-depth --path-tracing --save-lead, then --state FIRST_OUT/lead.state in place of --save-lead. 939 host intervals per run, actual Vulkan swapchain, nominal USA rate ~59.83. Capture harness and scripted input use copies and a per-job save directory. Never run performance trials at the same time as capture jobs.

The screen hash fed correlated components to the disk sample (seed, seed*13). The projection magnified coherent vertical bands. Switching the flashlight also reset the entire direct history, including AO. Separate their validity, decorrelate neighbouring direction samples in both dimensions, use a per-surface sample count for the torch, shade tube masks at the nearest point, then filter only the two soft terms once outside history. Point and segment masks retain four depth-aware taps. Local RT sample locations now stay deterministic. Checkerboard PT still traces half the columns. Both parities now use the same local plane weighted reconstruction. Use neighbourhood variance to limit history, without resetting it on isolated hot hits. Never reproject actual raster textures, HUD or weapon.

Slot 1 pulse peak for Fourier bins 90..111 was 0.6048 codes on 61912f7, 0.0846 on filter1 (decorrelated sampling, separate validity, spatial filter, equal footprint), 0.0791 with the new accumulation and layers. FP32 receiver RGBA instead of FP16 gave 0.0786, not a meaningful gain. The slot 2 idle mean absolute frame change at FP16 and FP32 was 0.361 either way. The camera log gives 8 GTE units per world unit and the bias of 0.38 is in world units. The quantisation hypothesis does not account for these measurements. Retain the lower bandwidth format. No large shadow bias.

Even in the raster control, slot 2 at +181..202 differed by 0.307 codes per adjacent frame but only 0.029 at a two-frame interval. The pre-quantisation dither was computed at alternating VRAM coordinates 384 native pixels apart. Fold the x coordinate to the current page before hashing. The display curve and authored light animation remain intact. Slot 1 has a large actual light change even in the raster control (mean 5.828 codes between frames, 60.47 codes range of frame means). It cannot be used as if every pixel were constant.

|7.8 variant|FPS|work p95 ms|interval max ms|over 25 ms|
|---|---:|---:|---:|---:|
|61912f7 cold|59.647|14.761|21.809|0|
|61912f7 from lead|59.703|14.575|21.565|0|
|filter1|59.752|12.839|24.521|0|
|Intermediate layers FP16|59.327|16.749|53.593|1|
|Same with FP32|59.761|11.313|20.600|0|

Tick 2781 in the intermediate FP16 run took 8.263 ms before present and 45.316 ms inside present including waits. Repeated runs vary with machine load. This is a real outlier and the FP32 pair alone cannot establish a performance advantage. All five runs reported zero dropped samples. Queue snapshots are not listening tests.

## Offscreen animation and blend sources

NTSC-U MAP GT4/GT3 command setup at 0xa6240 and 0xa664c takes bit 25 of the last word as the semi-transparent flag. Only the nonzero STP texels of these materials belong to the separate layer. Solid texels still stop rays. Filtered material tiles and 16x16 coverage are shared with the main tree. The GPU reads a second interval appended to the dynamic index, behind the last solid node and face. Stop at the nearest opaque depth, accumulate signed ABR contributions in display space on the first glossy leg. The soft lighting and panel atlas cannot treat a translucent overlay as a solid blocker.

The active sprite loop at 0x1a850 uses the bitset at 0xa9018 and 256 records at 0xa9038 with stride 140. The live draw at 0xa4a2c reads atlas and frame pointers (+64/+68), tint (+72), remaining life (+76), scale (+84/+86) and angle (+98). Rebuild ray-facing sprites from the same world data every frame and decode each frame tile once per cache entry. The hatching egg callback 0x807ac uses two frames and a signed Q12 fraction at state+12/+16/+20. Interpolate the vertex stream privately, without mutating the shared model or calling the guest. The skeletal pose path, door travel and part selection remain independent.

Initial 3x Vulkan controls on copies of slots 1/2/3/6/8 produced 170/170/100/100/100 translucent triangles at +42. Active sprites varied from 15 to 158. At +27 in slot 3, disabling sprite contribution changed 134989 pixels with peak 25. Some views legitimately have no layer contribution.

Combat search used the 7.8 lead (tick 2170) with no actor edits. The advancing route put both type 15 actors behind the player at tick 2876. Their forward coordinates in the view basis divided by eight were -289 and -193. Including first glossy hits on rear actors changed 4779 pixels, peak 16 at this tick in the first candidate. The alternate turn faced a high wall while actors were displaced to the left, showed zero changes at the tested poses, and the player subsequently died. The per-tick game, actor and vital traces were identical between on/off pairs. An initial one-off pose summary had a missing newline in the Python command and was corrected before measurement.

## Final reconstruction and rear actor test

After the first iteration, a 16-texture cache of path phases with an eight-tap rolling estimate reduced quiet-scene delta from about 0.095 to 0.085 for about 8 MB extra and a 59.398 FPS, 23.928 ms peak on 7.8. The fixed version tried exact identity reprojection on a static view. Retained the identity fast path, removed the texture stack. See cycle.patch in the private evidence. The page-dither trial and eight-sample direct FIFO trial both achieved 59.828 FPS with 18.639 and 17.973 ms peaks. The final dev trial reached 59.476 with 24.380 ms peak. All had zero dropped samples. The eight-sample FIFO stores two exact bit masks and two valid counts in the existing FP16 target. During movement it retains at most the samples allowed by the local depth match and displacement. The display filter never feeds itself. Point light visibility bits never interpolate over time.

The first diagnostic removed outgoing radiance but could leave a black silhouette. Use --omit-rear-actors or --omit-rear-warriors instead to let the primary glossy ray continue to the background, leaving all other tests intact. The second vertex's high byte identifies a type 21 mesh for the latter test. The resolve pass uses the sign of the intermediate depth to mark an actor first hit. A partial actor footprint or change of occupancy shortens history locally even when the receiving wall has constant depth. The actual G-buffer, reflective surface and camera depth remain unchanged. The effect is intentionally limited by the actual surface finish. Early 7.9 approaches including the closer path found only small deltas, and trying to read an unfinished turn log initially failed. Repeated on completed captures only.

To reproduce, use python -B tools/validation/check_temporal_paths.py --exe EXE --cue CUE --states DIRECTORY --out NEW_DIRECTORY --route ROUTE --driver vulkan. Repeat pulse and layers with direct3d12. States use slot-01.state etc from private copies. The pulse case requires slot 1 at 196370 and slot 2 at 181333. It presses the lamp at offsets 42, 62, 82, 102, 122 and 142 and uses mouse motion starting at 79 and 109. Captures sample the first two changes densely and later changes sparsely. For each of 7.8 and 7.9 use that route's --save-lead snapshot as slot-01.state at 2170. The game advances normally under stick and mouse input after the snapshot. No guest pokes. The 3x paired combat and layer captures are not frame pacing trials.

7.8 and 7.9 each used a straight and a turning route on the final renderer. For 26 + 28 frame pairs the per-tick actor, player, basis and vital logs matched between enabled and omitted. Five and eight pairs respectively showed nonzero differences with a living player and an enemy centre behind the camera. The two soldiers at 7.8 tick 2930 have depth -434 and -343 and HP is 113. The proper background comparison gives 2389 changed pixels with 28 at least 3 codes and maximum 4. In 7.9 at tick 2810, the two type 21 actors behind the camera have depths -139 and -237 with different poses, player HP 2130. Their effect is real but barely visible, 664 changed pixels and maximum 1 code out of 255. No readable mirror image is claimed there. At 7.8 tick 2764 the centres are still in front, so the 103167 changed pixels are not proof of two actors fully behind the player. Off-camera test switches classify individual hit points. A zero delta for some angles is expected.

The test_section_scene.c check rebuilt with -O2 -Wall -Wextra -Werror for all ten states, including the quicksave. No skipped candidate mesh in those ten snapshots. Hatching was checked by controlled keyframes in private memory, not a complete playthrough of every animation. This is a hybrid renderer limited to the active USA section. The 4096 live face slots prioritise complete solid objects, then up to 1024 thin triangles and 256 sprites. Filtered 8x8 tiles and order-independent ABR accumulation approximate the first reflected segment. No general refraction, volume integration, arbitrary procedural effects or guarantee of representing every custom draw callback.

## Release 9824b3f

Private sibling directory AlienResurrectionReborn-0.1.0-dev-9824b3f-windows-x64-private, 46 files, 198964658 bytes. Executable SHA256 4812268d5c6eeb8be531445b34b1e1b8fce64584742642476467d8b36d84bc83. Six host language files checked against source. FFmpeg and splash match 61912f7. The release executable produced the same Vulkan pulse numbers as the development binary.

|5x stability, 8-bit luma codes|61912f7 Vulkan|9824b3f Vulkan|same shaders D3D12|
|---|---:|---:|---:|
|Slot 1 column peak +30..59|0.60475|0.07694|0.07700|
|Slot 1 moving column peak +88..96|0.14177|0.15907|0.15916|
|Slot 1 idle mean absolute delta|5.604|5.551|5.551|
|Slot 2 idle mean absolute delta|0.56583|0.09506|0.09506|
|Slot 2 idle local RT|0.30936|0.01432|0.01433|

The raw moving-band maximum actually rose. To test whether this is a coherent moving shadow flaw, repeat compare_toggles.py OLD_EXE NEW_EXE CUE STATES NEW_OUT from the repository. For each identical mouse input compare the same capture without room and flashlight shadows. Subtract the column signals before taking peak amplitude. From +88..96 the unshadowed peaks alone were 0.16727 and 0.16836, the residual dropped from 0.09208 to 0.02568, and the 16-pixel period alone from 0.06196 to 0.00713. At +42..59 shadow residual fell from 0.55026 to 0.01072, at +68..72 from 0.50553 to 0.00638. Early +30..41 was small in both (0.01035 to 0.01166). These are targeted diagnostics. They do not prove every moving detail is flicker free.

Vulkan and D3D12 each passed 30 layer comparisons. Vulkan slot 2 +9 changed 64393 pixels (14269 by at least 3, peak 11) for thin map surfaces and slot 3 +27 changed 135022 pixels (56342 by at least 3, peak 25) for particles. check_dynamic_paths.py in the shipping package used the same controlled repositioning as the earlier report. At +9, disabling the first reflected signal of a rear actor, door or prop changed 14886, 48505 or 29937 pixels. At +27 after moving to the right, the old left quarter had 0, 155 and 1 changed pixels respectively. This separate diagnostic removes the signal, unlike the natural combat background comparison.

check_shadow_rows.py passed both modes on 5x slots 2 and 8 with the existing thresholds (period amplitude <0.20, fewer than 40 outlier rows). PT slot 2 peak 0.01301 and zero flagged rows, slot 8 peak 0.09428 and four rows. Local RT slot 2 peak 0.04045 and zero rows, slot 8 peak 0.19170 with 12 rows, all at +192. Local slot 8 is close to the threshold, so retain that tilt as a regression fixture.

|Vulkan 7.8|FPS|work p95 ms|interval p95 ms|peak ms|over 25 ms|dropped samples|
|---|---:|---:|---:|---:|---:|---:|
|9824b3f A|59.598|14.096|17.315|23.423|0|0|
|9824b3f B|59.616|14.377|17.291|25.923|1|0|
|9824b3f C|59.457|14.995|17.451|23.915|0|0|
|Experimental live BVH partition|59.260|17.377|18.006|25.945|3|0|
|61912f7 repeat|58.893|18.956|18.994|30.195|10|0|

There are 840488 submitted draws in each playback window. In the release runs 95 work samples exceeded the nominal single-frame budget, 32 short audio queue observations and 1/2817 intervals over 25 ms. At 2763 in B, 7.283 ms before present and 18.627 ms during present including waits. Both builds slow down as the camera passes the two soldiers. Tested binning by surface area for live BVH nodes with >=64 faces, kept the original dynamic midpoint partition given the extra CPU cost and inconclusive GPU benefit. See sah.patch. The later reference also slowed down. Shared PC load and clocks make these samples unsuitable for proving either no frame drops or a speed advantage. A future step is GPU timestamps around visibility and glossy traversal on a sustained 7.8 loop.

## Additional live combat and evidence

To get a better reflective surface in the 7.9 combat, repeated two approaches with +/- mouse turns toward side panels in the packaged release. Run flank.py EXE CUE STATES NEW_OUT from the repository with the original 7.9 lead in slot 1. The input labels run and turn in flank.csv mean right and left here. Same on/off per-tick simulation checks as the straight walk. At tick 2761 in the first approach the actor centres have depth -120 and -64, HP is 2130, pose numbers are 266 and 263. Filtering out just rear warrior first hits changes 57383 pixels with 21110 at least three codes and peak 19. The strongest changes are to the right of the yellow stripe, mainly x=698..874 and y=390..704 of the 1280x720 frame. A facehugger covers the camera just afterwards. This is a material-dependent reflection, not a crisp outline on every wall.

The private evidence is in ../Reborn-temporal-checks-9824b3f. The offline viewer index.html contains nine pairs with a draggable divider and an optional amplified difference. The 18 PNGs are byte copies of captures. JavaScript syntax checked with Node. Checked PNG decoding, pair sizes, referenced links and SHA256 list. The set includes CSVs, two reproducible follow-up scripts and two rejected patches. Manifest SHA256 567f2f0ac49f0a9789a2d724a2503d1b3d03944ebe052aa24599461f54f6f1d3. 36 files including manifest, 89142900 bytes. Only numeric results, code and notes go to Git. The original 61912f7 package is preserved. Next tests should cover high density overlapping smoke, live egg hatching and custom animation callbacks outside the current fixtures.

Before cleanup the private scratch root build-dynpt held 3054 files (17215647571 bytes) with no links, no tracked files and no running game process. Free bytes C/D/E 24070778880 / 174218764288 / 22974730240. No profile, save, preview or memory card hash changed. Asset reads and captures were local on PC. No hardware inputs held. No system or persistent settings changed. The abandoned path_cycle.frag is included in cycle.patch. A PowerShell byte check initially used unsupported -Encoding Byte and was repeated with -AsByteStream. section.csv is readable as UTF-8.

Cleanup verified. build-dynpt and the unused test shader are absent. No test process remains. Re-read all evidence, the nine pairs, the old executable and the new package after cleanup. The profile hashes remain identical. Free bytes C/D/E 24067907584 / 174218764288 / 40199319552. No outstanding work on another device.
