# NTSC-U title pacing and HUD sight, 2026-12-27

PC only. AMD 880M, Vulkan 26.11.2, SDL 3.4.18, GCC 16.1, CMake 3.31.6, Python 3.10.
Started with C/D/E free bytes 24497238016 / 206632910848 / 46157651968.
Project-owned scratch build-menupace only. Keep the live profile and saves untouched.
Use tools/validation/check_title_pacing.py with local USA cue and fresh folders.

- f310a53 Modern 16:9 kept stock timing in title scenes and aborted the first recording at update 105. Disabled controls, light, HD HUD/text, PGXP and Original Rate separately. Only 4:3 reached update 714. Wrong option --no-legacy-60 failed, retried with --original-rate. 400% without a clock played the complete 4:3 route in 716 fields. A guessed assets directory was absent, used package textures and localization.
- t1 at 2x used title scale 8 and DEM step pacing. Opening title interval including entry 58.2 flips/s, first recording 3098..5095 (715 records), end 1725/54/1188. Narrowing fixed projection only while outside camera.await_world still aborted. t2 temporary diagnostics showed alternating back pages x=0/384 before the next wait, flip every 3 fields around 3900. t3 early geometry pass moved only 3 of 1491 vertices at 3901 due to mismatched PGXP tolerances. Rejected.
- First check_light_walk.py style1 run on copied slot 04 failed. The recompiled title loop at 8 prevented a safe load at 800, timed out at 981. Stopped the isolated test and checked interpreter dispatch.

## Diagnosis and changes

Only the Legacy 60 FPS option on the US disc selects the higher budget in the title loop. The original loop used scale 32, the same CPU budget as an unboosted PS1. The menu and player structures are separate from live gameplay. Use scale 8 for a valid menu actor (levels 30 through 33) or replay and keep the regular setting through loads. Keep combat overrides off in these loops. Switch to the interpreter when a snapshot request needs its safe VSync call stack. UI scaling, texture quality, MSAA, filtering and lighting settings are unchanged.

The first 16:9 replay broke at update 105 with elapsed game time 246. This was independent of lighting, controls, text and HUD. Restoring the fixed projection globally completed the replay but caused incorrect PGXP validation. Widening positions after validation (t4) made the camera move smoothly but could not restore polygons already culled at either side. A temporary return-address trace then grouped GTE calls by the high bits of the return address. Preserving 0x23FEC or the groups at 0x1, 0x2, 0x6, 0x7 or 0xA alone did not help. Group 0x3 did. The crosshair projection at 0x34AA0 alone still failed. Restricting the change to 80035160 (0x35C14, 0x35660 and 0x352F0) completed the replay with full-width world geometry. Both the fixed and high precision paths now agree on these tests. No recording integrity checks were disabled. This isolates the sensitive projection, without identifying every subsequent change in actor state.

Legacy waits at the recorded input boundary (return address 0x1FB9C) in 80030E68. One DEM packet advances the simulation once. Additional VBlanks run scheduled events. The preliminary 1..6 step guard shortened demo 8.5 by twelve fields because of two 7s. Release supports steps through 8. Do not equate the recorded duration to the runtime of the stock interpreted port. The game used to run each update as soon as the emulated CPU finished drawing.

The hardware backend keeps one bounded scene from a complete back-page submission. It inverts the next GTE basis, computes the relative camera transform and draws the scene from intermediate positions into the displayed page. Lighting uses the interpolated view. Both pages are still flipped by the guest. The renderer does not invent inputs, animations or combat events. Split batches, texture eviction, missing PGXP data and camera cuts can suppress intermediate draws. Restoring VRAM and shutting down discard the scene. The title bar distinguishes rendered FPS from guest flips. The original recording still drives the cadence of enemies, HUD, weapon poses and events. Occlusion at a moving edge can change on a guest update. This is not a guarantee of 60 independent animation poses per second or VRR scanout.

Crosshair option 1 now uses a white bead with a subdued thin ring and a dark rim. Native packets still determine position and timing. Attract playback can draw this sight alone, without exposing other HUD panels. All other option numbers remain unchanged, including PS1 at 0. No user INI migration.

## Reproduction

Use an unused working directory for each run, the same private cue and the old and new executables. The second fixture uses a private copy of slot 04 at host tick 83553. Never check these inputs into Git.

```powershell
python -B tools/validation/check_title_pacing.py $old $cue before5 --window --fixture --frames 4290
python -B tools/validation/check_title_pacing.py $new $cue release5 --window --fixture --frames 9480 --check
python -B tools/validation/check_title_pacing.py $new $cue newgame --fixture --scale 1 --frames 2650 --press 850:cross:6
python -B tools/validation/check_title_pacing.py $new $cue classic --profile vanilla --frames 4930 --scale 1
python -B tools/validation/check_light_walk.py $new $cue $states releaseSight style1 assist1 style0 --jobs 1 --scale 3
python -B tools/validation/check_russian_ui.py
```

The two initial sight tests (style1 and assist1) were stopped after proving the load timeout. The short guard tests then loaded from tick 800 and resumed at 83554. Both wrappers initially expected the pre-load limit 1150 and failed that assertion. The regular light walk uses the correct post-load tick. GCC standalone legacy, PGXP and settings tests exited 0. The first manual settings build lacked generated identity.h, corrected with -Ibuild-menupace/fast. Russian UI validation passed 300 sorted translations and 242 required labels.

## Timed window checks

Radeon 880M Windows PC, Vulkan, shader SDK 1.4.350, driver 26.11.2. USA SLUS-00633 with intro skipped. SDL3 non-focusable silent test window. The user settings fixture selects internal scale 5, aspect 16:9, MSAA 4, PGXP CPU, culling, world and depth, HD textures, MMPX 4, mipmaps, AF 16, Lanczos, true colour, RU HD text and Legacy lighting. The earlier headless runs named base, boost, check, iso, scope and t1..t4 used the Modern preset plus filtering, without forcing the HD/depth pair. Their rates use guest fields, so only the window runs below are wall-clock results.

Measure distinct guest flip changes and completed geometry passes at the end of the application frame. Count neither loading screens nor repeated presents. For the title, start counting after the first 45 menu updates, once the actor exists. The script checks that no extra draw overlaps a native flip and reports the 99th percentile between new pictures. This measures the game loop, not the physical scanout.

- Previous f310a53 in the same window fixture gave 35.46 FPS in the initial menu and 30.48 FPS during the shorter return-menu sample. Its first demo lasted 3.293 seconds, reaching only update 105 with 31.58 FPS during that short interval. No 10 FPS one-second span reproduced in these particular windows.
- Intermediate 96edcc6 passed the first demo. The second returned the correct 407 updates and 1288 elapsed ticks, but its span measured 1289 fields. This failed the regression assertion. At 8849..8858, packet 248 crossed a field before reaching the wait. Charge the spent field against this packet at the next wait. Also observed that 30/31 were just the first two menu variants. The game increments the selection at 8001EB68 and wraps at 34. Include variants 32 and 33 in the title budget and the outgoing HUD actor guard.
- For a reproducible final rotation replace the release command above with `python -B tools/validation/check_title_pacing.py $new $cue rotation --window --fixture --frames 21100 --check`. The two shorter fixtures exercise the saved slot and New Game path. On 96edcc6 the new game switched into the 1.4 load at the stock scale, then playing=1 at scale 8 through tick 2650. Unboosted Vanilla finished the first 715 updates with 24.30 native flips per 59.94 fields and no additional passes. Slot 04 loaded at 83553. A displaced aim test moved the HUD target from (191,119) to (221,105) and returned smoothly in the trace.
- Compared first sample of every packet against a 4:3 Modern scale 2, manual CPU 400% control run. All 715 frames of the 16:9 preview matched on step, time, section, actor, HP and XYZ. The earlier stock interpreter control also reached the same endpoint, with six different XYZ reads and 73 different step reads at packet boundaries. Thus the exact comparison is against the same CPU backend. No new DuckStation session was involved.
- In the two-demo preview, twelve successive 2x captures, fields 3898..3909, had eleven nonzero mean absolute luma deltas (5.44..7.16 out of 255). The lamp moves between native flips. The rejected projection-after-culling pass had missing geometry on the far left that was restored by scoping the original projection. A separate close-up in the private HTML compares the original bracket HUD option, aperture and PS1 from the same save.

## Release 1a74d52 in the window fixture

|Phase|Fields|New views|Native FPS|Rendered FPS|p99 ms|Worst ms|Lowest rolling FPS|Last update|
|---|---|---:|---:|---:|---:|---:|---:|---:|
|menu 30|650..2416|1757|59.52|59.52|17.45|17.88|60|1802|
|demo 9.1|3098..5095|1978|21.35|59.23|17.71|66.53|50|714|
|menu 31|5613..7379|1757|59.52|59.52|17.50|27.86|60|1802|
|demo 8.5|8072..9360|1276|18.81|59.27|17.66|83.94|55|406|
|menu 32|9879..11645|1757|59.52|59.52|17.42|23.57|60|1802|
|menu 33|18867..20633|1757|59.52|59.52|17.33|23.01|60|1802|

Lowest rolling FPS uses one-second intervals beginning with a new picture, stopping at the last full interval inside the sample. This excludes the transition hold and loads. New pictures are counted immediately after the first field of each span. On the first two demos there are clusters of skipped intermediate views, e.g. fields 3759..3761, 4798..4812 and 8553..8556. Overall p99 is close to display cadence, but isolated intervals near 67 and 84 ms are visible. For a follow-up, trace the specific fallback guards and inspect near-plane and cut handling on those records before trying to render them. The 320x240 24-bit movie segment at 11713..18424 kept the disc timing. No gameplay HUD visibility was recorded in it. The last menu appeared at level ID 33. These checks cover one rotation on this PC. Other backends, other regional discs and the Steam Deck were not exercised.

The release trace also matched the 4:3 control on all 715 sampled records of demo 9.1. The updated wait at 8849..8857 took eight fields for packet 248. The check for a duration of 1288 fields passed without relaxing its tolerance.

## Evidence and cleanup

PC only. Retained the private 1a74d52 package next to the repository. Its executable SHA-256 is `110f5d40e30bf1fd212aab0f7990abaf290ed324d00f2c88e27a7d3ec122d5fa`. New Game on this build reached 1.4 with scale 8 through tick 2000. All three final slot tests loaded, including the moving aim test. The aperture screenshot matched the intermediate build byte for byte. LE-check/index.html references three verified 1280x720 screenshots and Validation.zip. Verified all 33 entries, including rotation.csv with 21100 records, a source patch, test scripts, frame samples, diagnostic excerpts and summary. ZIP length 6289877 bytes, SHA-256 `d3613705f2d51549d83b33d03a2631c4406ab69991fd7fd46ad44eb871b1bd5f`. Local files only.

Pre-cleanup C/D/E free bytes were 24523771904 / 206632910848 / 45460176896. The session-owned build-menupace tree contained 430 files and 576656162 bytes. The intermediate 96edcc6 package was a 37-file copy of its stage (48866538 bytes). Verified each hash, resolved paths and link checks, plus slot 04 and release executable. No test process or system input remained. The seven live profile files were unchanged between the recorded profile checks. No system settings were changed.

Both scratch paths were absent after cleanup. Final C/D/E free bytes were 24523677696 / 206632910848 / 46086848512. Rechecked the release executable, prior f310a53 package, HTML, original captures, archive, live config, card, quicksave and four slots. No test process remained.
