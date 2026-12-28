# 2026-12-28 • Moving shadow edges and 7.8 frame delivery

Working tree eae0ef6, packaged baseline efb9a8a. Windows PC, SDL 3.4.18, GCC 16.1 MinGW Release, US disc. Started 18:15 local with C/D/E free bytes 23691771904 / 174218764288 / 35321270272. No Deck. Scratch build-edge78 in repo with copies of saves, package assets and the wall study scripts. No changes to the player profile intended.

The 21.5 ms figure and 180 close frames belong to the earlier wall study. Rechecked its Jnear3 data (no Jnear2 file). At 2365 the present gap was 20.95 ms but GPU activity only 10.43 ms, with 956 → 1,634 draws. Reproduced the workload step with check_frame_time on 7.8 and diagnostic PM variants ref78 and stages. The control route had a 20.649 ms peak interval. Instrumenting the beginning of the render passes gave 104 / 3000 / 17 / 55 / 2900 µs at GPU counter 2364 (frame 2365), including receiver and color submission. Rnear1 and Snear1 raw PresentMon results are unusable for display and GPU timing, all events dropped. First analysis on an empty display set failed and was adapted to report missing samples. Never treat missing data as zero latency.

## Rejected runs and instrumentation

* A used a confidence gate on low-contrast penumbra motion, changed contact weighting and increased AO history on pans. Tracked walking reversals above 3 went from 54 to 37, but ladder phase error rose from 0.03573 to 0.04293. Also tested a partial buffer submit for 1200+ draws after direct visibility. Anear1 reduced the first color submission at 2365 from 2900 to 883 µs, but next host time hit 18.36 ms. Removed that split.
* B attenuated history at the leading screen border. Rails 0.03489, pitch and yaw essentially unchanged. Bnear1 with diagnostic always-on-top, non-focusable window as in Anear1 confirmed fullscreen at 2880 × 1800, neither hidden, occluded nor minimized. Both captures still have no valid display events. Receiver at 2363 → 2364 by GPU counter, raster submission 207 → 1080 µs, panel collection 28 → 77, collect_room 640 → 2117, panel shadows 30 → 36. Instrumentation script first insertion used the wrong loop spelling, corrected before running.
* C capped AO history at 0.84..0.65. Bad on every path including pitch 0.05337. D increased history where the plane matched, shortened reuse on fast pans, gated on the beam difference. Pitch 0.00639, yaw 0.02662, rails 0.03540, walk 0.01037 but yaw had one extra tracked reversal. All runs used the two visibility phases, fixed GI and reflections. Measure single-run reversals separately with flow.py against identical reference feature tracks.

## Beam results and performance controls

* E tried a different pan clamp and ran a CPU model-indexing worker after panel collection. Yaw 0.02661 and rails 0.03608. In Enear1 receiver median fell to 1.77 ms from 1.92 in Snear1 but p95 barely improved, near-case wall clock worse, host-to-submit 42.321 ms median. No evidence that this reduced tail latency. Moved the join before collect_room to protect all exits for the next tests. CPU info CIM query denied and generic registry enumeration failed. A direct ProcessorNameString read identified Ryzen AI 9 HX 370. SDL identifies Radeon 880M AMD driver 26.11.2 (LLPC). Windows 120 Hz, 5x internal, VSync, MSAA 4x, MMPX 4x, 16x AF, path shadows, full depth, torch, default Vulkan queue 3. No system input.
* F varied the paired emitter sample through eight distinct diameter directions, fixed radial second moment. Greatly increased phase error on rails to 0.05002, 450 pixels >=4 on average. Discarded. G kept angular strata and the stationary full disk, reduced variation in squared radius during motion around its original mean of 0.5. G pitch/yaw/rails/walk change MAE 0.00610 / 0.02598 / 0.03059 / 0.01024, against efb9a8a 0.01477 / 0.03944 / 0.03573 / 0.01038. Near outliers (pixels >=4) on rails 133.7 → 52.83, yaw 14.19 → 7.31. Walking 0.61 → 0.89 pixels. Gnear1 forced serial indexing. First H dispatch requested an as-yet unavailable orchestration helper. Retried successfully when the preceding capture returned.
## Cost and correctness of the 7.8 pass

Replayed the lead at 2170 from control in an independent non-focusable fullscreen process with synthetic game events, including the 12 small look pulses, as in latency.py. Hardware layer for profiling only, clock/test.json and pass.c, local to the test process. Compare sums of 19 timestamps via pass_stats.py, not directly with PresentMon GPU Active. Different submission and instrumentation overheads apply. Event 2769 at the soldier can include 11.25 ms of host fence wait even though the game work fits its budget.

Gnear1 kept the new shadow settings and forced serial indexing. H combined the model worker with sampler grouping of disjoint opaque patches and selective sampler binds. Seven combat images 2367,2641,2759,2770,2787,2800,2930 identical between G and H. Rejected both changes. Hnear1 worst submission gap 24.42 ms at 2306. The average sum of timed GPU passes across 2740..2799 increased from 17.458 to 18.359 ms (35 → 54 out of budget). CPU receiver time alone did not justify the added complexity.

I eliminated the extra copy of up to 4096 RayFace records between dynamic_scene and ray_scene_index. At 2769 the live set has 2181 solid faces at 848 B each. Build them in the existing single-writer staging area, then emit the ordered tree to its original target. Layers and immutable MAP retain their independent copy paths. Reuse the already computed per-face bounds in leaves with the same 0.015 padding. Avoid hot out-of-line MinGW min/max calls for finite geometry. No reordering, change in ray count, shading resolution, MSAA, light limits, in-flight count or input sampling. Test all leaves with negative coordinates, permuted faces and material IDs, then overwrite the staging area with a separate in-place pair and verify the first tree is intact. Unit cell/ray/section tests passed with ten local states plus control/lead. Validation sources in tools/validation.

Inear1 p95 receiver 2.302 ms (Snear1 2.706). The 2365 submit gap persisted at 21.11 ms. vkI at 2740..2799 mean 16.351, p95 18.787, max 19.835 ms, 25 of 60 over 16.667. J branchless air samples gave mean 17.133 ms and slower world shading in the close segment. Discarded and regenerated shader assets. Passes are not time-isolated from external power and desktop load. Treat these numbers as diagnostic, not a sustained speedup.

## Shipped result and checks

Local Windows package AlienResurrectionReborn-0.1.0-dev-adacef9-windows-x64-private. SHA-256 8c49554d8ceac4bd63d3045e3e297441a8013303107d43bcd94b8d54270c4ac3 for AlienResurrectionReborn.exe. The regular build recompiled the diagnostic translation units. All other 45 files match efb9a8a. Local commit adacef9. No remote update.

G shader settings + I staging and bounds. For moving receivers, integrated AO history 0.998 → 0.76 as pan increases, 0.995 on forward travel. During lamp motion retain up to 0.69 of the last beam for small differences only. Reuse still requires plane agreement and clips to the current neighbourhood. Moving lens pairs retain opposite azimuths. Squared radius varies 0.44..0.56 with the same mean. Stationary disk sampling unchanged. This is a reduced-variance approximation for moving receivers. No denoising pass over the picture.

Re-run check_motion_paths.py with --shadows-only, 3x scale, 4x MSAA, MMPX 4x, 16x AF, torch and PT with traced shadows. Moving ticks 51..86 or all ladder differences 66..112. The package reproduced G. Test phase sensitivity and tracked brightness changes are different measurements.

| Route | Phase change MAE old → new | Tracked reversals >3 old → new | Mean flash old → new |
|---|---|---|---|
| Pitch | 0.01477 → 0.00610 | 49 → 47 | 0.15573 → 0.15610 |
| Yaw | 0.03944 → 0.02598 | 161 → 162 | 0.29918 → 0.29926 |
| Rails | 0.03573 → 0.03059 | 806 → 799 | 0.32312 → 0.32183 |
| Walk | 0.01038 → 0.01024 | 54 → 42 | 0.15544 → 0.15307 |

Pitch and yaw mean flash are marginally worse. One-replay feature tracks include real motion, texture detail, moving shadows and changing light. The reduction in phase sensitivity does not translate to that same reduction in visible flicker. Seven packaged combat captures matched the G control with the same shadow shader pixel for pixel, including the soldier at 2770. Compared to efb9a8a the maximum frame mean absolute change was 0.44832 at 2641.

Fullscreen Znear1 and Znear2 are identical code with diagnostic QPC and stage stamps. All PresentMon trials marked every sample as dropped (Composed Flip). The near2 pair skipped PM entirely and used the application's monotonic clocks in sequence. No verified physical display latency, GPU Active or monitor FPS from those zero-valued records. GPU pass timestamp probes above are a separate measurement. The question about active display status remained open. No change to power or display settings.

| 940 ticks at 2200..3139 | Engine fps | Worst engine ms | Engine >20 ms | p95 host ms | p95 receiver ms | p95 submit interval ms |
|---|---:|---:|---:|---:|---:|---:|
| Snear1 base | 60.000 | 18.923 | 0 | 10.090 | 2.706 | 17.534 |
| Znear1 final | 59.733 | 22.796 | 10 | 9.806 | 2.331 | 17.841 |
| Rnear2 base | 59.785 | 27.272 | 3 | 10.693 | 2.774 | 18.111 |
| Znear2 final | 59.814 | 20.516 | 2 | 9.583 | 2.170 | 17.942 |

The second comparison uses the same stage stamps on both builds. A faster CPU pass did not guarantee shorter display intervals. At 2365 the final CPU work took 10.869 ms but the interval between Vulkan submissions was 21.020 ms. Remaining issues include camera edge noise, occasional GPU overruns with the close soldier and variable presentation. Repeat independent-flip captures under verified display conditions. Investigate descriptor pool growth at 2365 and overdraw in the 5x multisample pass before any pacing change.

## Release replay and local evidence

The unmodified windowed executable on the full route returned 60.000 engine FPS across 940 intervals, 939 flips, no gap above 25 ms and no dropped audio samples on both versions. Median work 7.496 → 7.185 ms, p95 10.678 → 10.612, peak interval 20.649 → 19.218. Work above budget increased from 2 to 9. Draws identical at 841586. Thus neither this good average nor the fullscreen pair is proof of a 60 FPS lock.

Local sibling Reborn-edges-20261228/index.html contains 12 comparisons with a divider, two phases for the first five and four plots of Rnear2 and Znear2. The earlier attempts to record all variants in a single command exceeded Windows command length. Recovered with split writes and per-variant diffs. The scratch CLI checks for the prior wall report and path shaders used invalid wildcard paths on Windows at first. Repeated with rg -g. Some transient progress reads saw absent or still locked logs. All used measurements are from completed runs.

Reproduction commands in reproduce.txt, variants.txt and worker/group patches. Use fresh scratch paths and user data, copy diagnostic scripts into scratch. Use the same current shader header when building the regular package. Review measurements offline with python -B study.py and node check_view.cjs . in the archive. 152 artifacts, 179170779 bytes, all file hashes, PNGs, Python syntax, image paths, phase selector, divider and chart data checked. SHA-256 of sha256.txt is 992ee129125933c5c9b18c22e483e59fcd3722158780a37e0dac88302efb3414. No private save or executable in the evidence directory.

Before cleanup, build-edge78 had 4740 files / 12342025749 bytes. Verified absolute directory, no links, no tracked files and no active processes in scratch. C/D/E free bytes 23788064768 / 174218764288 / 22595235840. Original saves and settings hashes match initial snapshot. Tests used internal replay input and process-local environment settings only. No Deck used or external settings changed. Keep efb9a8a, adacef9, all original research and the local evidence.

Removed only the guarded scratch tree. Rechecked its absence, all 152 evidence hashes, interactive viewer logic, final package hash, all 45 support files and the original profile hashes. No residual test processes, simulated inputs or cleanup items. Free C/D/E bytes 23787503616 / 174218764288 / 34952249344.
