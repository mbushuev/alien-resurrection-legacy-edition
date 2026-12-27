# Moving geometry and direct visibility, 28 December 2026

Private PC experiments against 37c0ff1 on vanilla-restoration. USA disc, SDL 3.4.18, Windows, AMD Radeon 880M, Vulkan, GCC 16.1, Ninja, CMake 3.31.6, glslang and SPIRV-Cross. No Deck session. Isolated scratch directory build-dynpt contained a generated tree (1767 + 302 functions, 29 + 2 warnings), tool binaries, copies of the ten snapshots, isolated command-line test profiles, screenshots and logs. Starting free space C/D/E in bytes 24116936704 / 174218764288 / 40839380992. The first timing preflight was cancelled before launch because the user's instance was running. Subsequent timings were taken after that instance closed.

## Reproduction and observations

Use tools/compile_shaders.py and the standard private Release build. Run tools/validation/check_frame_time.py EXE CUE TEXTURES OUT 7.8 --modern --torch --window --full-depth --path-tracing --save-lead. For repeats replace --save-lead with --state FIRST_OUT/lead.state. Omit --path-tracing for ordinary local RT. Each OUT must be new. Windowed Vulkan, actual swapchain, silent SDL, modern Russian, 5x, 4x MSAA, Lanczos, HD, MMPX4, mipmaps, 16x AF, full PGXP, 16:9. Frames 2200 through 3139, 939 flips. Intervals are paced host times including waits, not GPU timestamps. Queue snapshots are not underrun counts.

|Run|FPS|work p95 ms|interval max ms|intervals >25 ms|dropped audio samples|
|---|---:|---:|---:|---:|---:|
|37c0ff1 cold PT|59.528|16.321|21.162|0|0|
|First new full 480x270 PT|56.459|21.953|26.363|5|0|
|First local RT|59.828|9.109|18.111|0|0|

The local run and both PT runs had 840488 submitted draws. At 2787 both PT passes peaked. Host work before present was 6.877 then 5.990 ms, present including waits rose from 14.272 to 20.364 ms. Full dual-tree stochastic transport for every pixel every frame exceeded budget. The first PT version passed check_room_rays.py --driver vulkan --path-tracing (registered range 0.620/0.660/1.173, row residual 0.508, ramp excess 0.947/1.614/1.054). In the initial +27 cold pairs, suppressing only rear moving hits changed 10604 pixels at F5 and 4659 in slot 2, but peaks were just 2 and 1 codes. Slot 8 had no moving rear signal. This alone is weak evidence for enemies.

Run tools/validation/test_section_scene.c linked with section_scene.c, ray_scene.c, texcache.c (-O2 -Wall -Wextra -Werror -Isrc/render), with quicksave.state followed by slot-01.state through slot-09.state. The first assertion requiring doors in every scene was wrong. Slots 1 and 9 had no active type 245. Test the actual objects and tree limits instead.

## Implementation and scope

* The immutable MAP tree uses eight-bin surface area splits above small leaves. The moving tree uses midpoint splits and reusable scratch. For the NTSC-U guest the object pool begins at 0x10d1d0 with 96 entries of stride 388. Rebuild only from live objects with a draw callback. Resolve the mesh through 0x990fc and 0xb91c8, the model material base through 0xb92c8 and the 16-byte VRAM descriptors at 0xb94c8. Positions are Q12. The draw dispatcher at 0x3e234 passes pose+0x290 to the model renderer. The host applies the draw pose, per-axis scales, part masks and bone stack directly without executing guest code. The type 245 door reads its own style at 0x9ab18 and the travel at state+6, because a portal can be passable while a leaf is still moving. MAP surfaces and live geometry share 8x8 filtered RGB and a separate 16x16 binary cutout for ray tests. No camera warm-up or previous frame geometry in the PT tree.
* Direct visibility runs on the 576x360 page pass in local RT and PT, with up to 64 current engine lights. Store each point/segment blocker in one of 3 exact integer masks, 22 bits per float. Use a jittered point on a segment, a 4.5 unit flashlight disk and a cosine ray up to 64 units for AO (blocked multiplier 0.46). Depth-checked history for the lens and AO. The direct pass replaces the beam and room cube passes when it succeeds. The emissive panel atlas remains separate from the live light list. Fallback raster shadows and screen contact are still available without tracing. Hardware primary visibility, software secondary BVH traversal, up to three intersections and one sampled live light at the first hit. No API-specific hardware RT required.
* Full 480x270 dual-tree shading missed budget. Instead recalculate 240x270 alternating sites and reconstruct the 480x270 output from depth-matched neighbours and world reprojection. Do not copy a reflection blindly when the receiver moves or its colour changes. The primary resolution, MSAA, texture filtering, distance, object cap and bounce count never adapt to FPS. Filtered material slopes and cavity affect the roughness and coherence of the GGX cone, while the geometric plane stays intact. Diffuse radiance clamp 0.69, pre-beam emission estimate, beam offset (16,12,2), squared cavity, 0.32 highlight shoulder and 0.76 OLED curve mix. Flare energy uses visible cool prelit pixels with a compactness test and weapon coverage, not another per-light ray from the eye. Before the final grid fix, slot 2 peak flare change was 20 display codes, slot 3 was 11 and warm slots 4/8 were zero. This intentionally permits stronger white lamps than the old check_optics.py limit of 12.
* Direct3D 12 initially failed HLSL ps_5_1 compilation with X3511 on dynamic component writes. Use three explicit branches and restart D3D12 sampler batches when adding relief to receivers. Retested slots 2 and 8 successfully. The earlier CPU snapshot test now removes, moves and rotates an exemplar of each available class or sets half door travel, then verifies byte-identical reconstructed nodes and faces on restore. All ten snapshots passed, 374–1802 live faces and zero skipped candidates. At 7.8 flip 1467 the scene had 3 actors, 1 door, 13 props and 2181 live triangles.
* Private GPU control check_dynamic_paths.py takes --exe EXE --cue CUE --states DIR --out NEW_DIR [--driver direct3d12]. Use the slot 2 save at 181333. Translate the existing facehugger, a door or a prop behind the fixed camera via in-memory pokes only. Paired runs disable only first glossy hits of that rear class. No test assets or save data in Git. These are controlled rear positions, not evidence that every natural encounter shows a visible reflection.

## Follow-up on horizontal rows

The first ad hoc camera run lacked the window argument and stopped before launch. The corrected sweep used the same 5x renderer as the timing run. The old 3x grille test passed even with stripes, because it tested the reflection contribution near the grille. At 5x, turning in slot 2, bands remained without glossy reflection or diffuse bounce. Disabling direct shadows removed them. The 576x360 trace grid hits exact boundaries on the 768x480 depth grid every third tap. Hardware nearest selection could choose a different texel from the fractional coordinate used to offset the plane. This produced rows of wrong ray origins and self-intersection. receiver_tap.glsl now computes a single integer index for both texelFetch and the subpixel correction. Shared with PT, reconstruction, room tracing, contact and panel reflections. No global blur or enlarged shadow bias.

Reproduce with check_shadow_rows.py using the same switches as check_dynamic_paths.py. Slots 2 and 8, 12 ticks per slot with prescribed yaw and pitch. Compare shadow on/off, take the median luminance difference across columns 430–1429 and subtract the mean of rows four above and below. Sample the 450-row deck window in the residual. Count absolute residual above 2 codes, and measure the 10-output-row Fourier component. This does not classify all visual edges as defects.

|Development build|Slot|Rows over 2 / 5400|Maximum period-10 amplitude|
|---|---:|---:|---:|
|Before exact lookup|2|328|1.375|
|After|2|1|0.065|
|Before exact lookup|8|156|1.004|
|After|8|2|0.083|

## Intermediate timing checks

|Run|FPS|work p95 ms|interval max ms|intervals >25 ms|dropped audio samples|
|---|---:|---:|---:|---:|---:|
|Alternating paths|59.828|9.529|21.955|0|0|
|SAH and tagged moving mesh|59.827|11.604|19.161|0|0|
|37c0ff1 repeated from same lead|57.217|20.901|28.139|1|0|
|SAH repeat|59.672|13.629|21.029|0|0|
|Pan slot 2|59.828|5.984|17.823|0|0|
|Pan slot 8|59.827|5.510|18.005|0|0|

Testing used the machine's 120 Hz display, timer paced vsync and AMD proprietary Vulkan 26.11.2 LLPC. Hardware load and clocks vary. An interval over 16.7 ms is still possible even with no 25 ms outlier. The SAH build spent 4.25 ms setting up the small 7.8 MAP versus 2.91 ms previously.

## Repeated checks after fixing the grid

Development trial test75 measured 59.827 FPS, p95 work 8.721 ms, max interval 20.211 ms, no work overruns, intervals above 25 ms or dropped samples. check_shadow_rows.py on the candidate had 0 / 2 rows over two codes in PT for slots 2 / 8 (10-row peak 0.052 / 0.071) and 0 / 13 in local RT (0.036 / 0.187). check_room_rays.py --path-tracing registered ranges 0.64 / 0.50 / 1.166, off-axis shadow signal 15.58–17.07, residual 0.467 and red ramp maxima 0.702 / 1.250 / 0.935.

Packaged f3d3457 (SHA256 5d8528973ad2ece454d343a4372876bfabca5adc1f0b91dbae8daaeb61974289) repeated the 7.8 lead twice at 59.166 and 59.684 FPS, p95 work 17.968 / 10.010 ms. One 25.472 ms interval in the first run, max 21.549 ms on the second, zero dropped samples. First spike still on 2787 with 6.628 ms to host present and 18.830 ms in present. On Vulkan, the moving control changed 11898 pixels (actor), 44866 (door), 27072 (prop) at +9, peaks 18 / 9 / 27. Left quarter signal reduced to 0 / 204 / 7 pixels at +27, at most one code. Direct3D 12 passed rear MAP controls for slots 2 and 8.

The large near-camera orange effect on 2787 coincides with considerable overdraw. Instrumented emit() in a temporary build with --trace-lighting. Accumulate clipped bounding area per layer and flip from x1/y1/x2/y2 after scissoring. Reproduce with the lead and --stick 2300:1000:128:0:128:128 through frame 2804. A box is an upper bound and does not measure fragments. On flip 1467 the 1188 world primitives covered 942742 native bounding pixels in total vs 460878 on 1044. Only two actual transparent 3D submissions (168 bounding pixels) at 1467, so dropping translucent details would target the wrong work. Removed the diagnostic after saving the results.

## Rejected early depth experiment

A second depth-only submission for large opaque polygons preserved exactly all six Vulkan shots on 7.8 (2367,2641,2759,2770,2787,2800). Its first D3D12 PSO failed with 0x80070057. Preserving TEXCOORD0 as well as coordinates and material inputs then produced exact within-API parity on all six D3D12 shots too. Cross-API colour values can differ. The four-screen threshold triggered on 635 submissions. Two windowed runs measured 59.826 / 59.682 FPS with maxima 20.500 / 20.415 ms. A more selective six-screen variant triggered 61 times, with 108 early draws on flip 1467. Its paced run reached 59.380 FPS with a 26.120 ms interval on 2788, 6.884 ms before and 19.061 ms inside present. Unpaced headless host work p95 over 2710–2793 rose from 13.927 to 15.202 ms. The candidate could not demonstrate a reliable speedup, so it was removed. The local comparison folder preserves prime-depth.patch against f3d3457. Run tools/compile_shaders.py after applying. This experiment is independent of the exact depth lookup that fixed self-shadow rows.

## Submitting before swapchain acquisition

The window used to wait for the back buffer before submitting an already recorded scene. In 61912f7, enqueue gameplay and the traced lighting work that uses the scene targets first, then acquire and composite the result with the UI. Both command buffers use the same queue and the existing display fence. This overlaps a potential wait with useful work and keeps the existing frames-in-flight limit. No change to shader settings or target resolution. Movie UI, ordinary rendering and offscreen captures retain their normal composition paths.

|Run|FPS|work p95 ms|interval max ms|intervals >25 ms|dropped audio samples|
|---|---:|---:|---:|---:|---:|
|Scene only, split7|59.828|9.482|19.954|0|0|
|Scene only, split72|59.521|15.252|24.848|0|0|
|Scene plus lighting, ahead7|59.830|9.045|19.367|0|0|
|Scene plus lighting, ahead72|59.827|9.406|20.185|0|0|
|Direct3D 12 slot 2 pan, w12 (170 samples)|59.822|6.193|17.649|0|0|

The second scene-only trial reached 487 audio frames in queue with 11 short intervals. The two scene-plus-light trials stayed above 1585 with zero short intervals. Keep the latter variant. These small samples on a shared PC are not a worst case bound.

## Private Windows build 61912f7

The executable in ../AlienResurrectionReborn-0.1.0-dev-61912f7-windows-x64-private has SHA256 178122b5ef4cdf172804fe2846095559c9f454aedaa15a05e53a558c3728e2bb. Built from the private generated sources with tools/build_windows.ps1 and local SDL. Copied local media support from 37c0ff1 and verified the FFmpeg binary and original splash (2ea21fbda16e21d03f85ed8fb9b810b46aa325d20adabb9ec79c17403f5ceba4). All six packaged host UI files match the sources.

|Vulkan 7.8|FPS|work p95 ms|interval p95 ms|interval max ms|work over budget|intervals >25 ms|dropped audio samples|
|---|---:|---:|---:|---:|---:|---:|---:|
|final7a|59.828|9.252|17.152|17.855|0|0|0|
|final7b|59.827|9.402|17.346|19.040|1|0|0|
|final7c|59.827|10.809|17.292|18.657|7|0|0|

All three runs had 840488 submitted draws. Out of 2817 consecutive intervals in three independent playback windows none exceeded 20 ms. Slowest ticks were 2683, 2368 and 2788. Eight work samples still exceeded the nominal frame budget. No short queue flags. Minimum queued sample frames were 1174, 1877 and 1915. These are host observations with a silent output device, not an acoustic listening test or a guarantee of zero stutter on other loads.

On 61912f7 the slot 2 cold moving checks at +9 reproduce the same 11898 / 44866 / 27072 changed pixels. The old left-quarter site at +27 had 0 / 204 / 7 pixels of difference with a peak of only one code anywhere. A reflection can be very dim when the object moves into a different part of the room. This verifies removal as well as a visible initial reflection.

The packaged check_path_tracing.py compared ten cold saves with and without rear hits on Vulkan. At slot 2 tick +27, rear geometry changed 117430 of 921600 pixels, 26836 by at least three codes, peak 13. At that same tick slot 4 had no rear contribution and slot 8 only ten pixels with a peak of one. This is angle and material dependent. Lens flare peak RGB deltas at +27 on saves 0, 2, 3, 4 and 8 were (1,3,6), (4,10,18), (2,5,11), (0,0,0) and (0,0,0).

The final Vulkan sweeps produced byte-identical CSVs to the corrected grid checks, both local RT and PT. For PT the before/after counts on 5400 tested rows per slot were 328 to 0 for 2 and 156 to 2 for 8. Both flagged rows in 8 occur at tick +192 (y=846, 911). The direct shadow contribution is concentrated in the middle of the image. Across the ten consecutive 100-pixel windows from x=430 the y=846 median differences were 0, 0, 0, -15.5, -22, -28, -11, -7, -2.5, 0. No repeated ten-row pattern like the old defect. The row test can also flag local edges. The two captures are included for inspection.

Local evidence outside the build tree is in ../Reborn-dynamic-checks-61912f7. Open index.html and drag or use the slider. The first pairs are the development build before the texel fix vs the final package, not the old release. The tilt pair isolates direct shadow at +192. The lighting pairs compare 37c0ff1 and 61912f7. The moving pairs toggle only a single class of rear hit. The SHA256 manifest covers 16 verified source PNGs, the viewer, measurement CSVs, the rejected patch and the area counter snippet. Verified 32 entries and checked the viewer JavaScript with Node. SHA256 of sha256.txt is 142507d9d0b40f194ea6267e77e7429b446cba5f41ed04b67e201ffc03d8af35. The timing table has 23 series. warm7/old7 are the prior release, test7 through test75 are development, ship7a/b are f3d3457, ztest runs are rejected depth trials, final7a/b/c are 61912f7. Slot 2 and 8 pans are separate from 7.8.

Limits and next checks include natural enemy encounters behind the player, specialised draw callbacks, transparent glass, particle effects and the approximation of texture and lighting outside the frustum. The 4096-face moving budget favours complete nearby meshes. This is a hybrid renderer for the active US section, not all campaign geometry resident at once. Future perf work should measure GPU timestamps and compositor delivery on a longer walk. For the remaining two flags compare later turns with different floor occluders.

Pre-cleanup inspection recorded 1846 scratch files (6254414984 bytes), 46 unmodified interim package files (198898098 bytes), no links and no game process. Free C/D/E bytes 24071217152 / 174218764288 / 34029035520. The throwaway prime_depth.frag is preserved in the rejected patch. Runs used only scripted in-process input, isolated save paths and process-local environment settings. The user's Reborn INI changed when their original game was closed. It was left alone. All inventoried card, state and preview hashes still match.

Cleanup verified on PC. The checked build-dynpt directory, superseded private f3d3457 copy and unused prime_depth.frag are absent. No test process remains. Re-read all 32 evidence entries, the package and profile hashes after cleanup. The 37c0ff1 package and the new 61912f7 package are intact. No simulated keys or system settings to restore. Final free bytes C/D/E 24088387584 / 174218764288 / 40493383680. No other device was used.
