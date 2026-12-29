# Steam Deck CPU wait and panel shadow trials, 29 December 2026

Parent 4c6a50f on vanilla-restoration. See [the preceding runs](2026-12-29-deck-passes.md). New isolated scratch directories qa-pt39 and build-deck-pt39. Free before tests, bytes for Deck home and tmp 24400977920 and 7683903488, PC C and E 21806182400 and 30175006720. Full battery. Real OLED Deck Desktop Mode, Wayland 90.06 Hz VSync, original profile and copied saves. AppImage 1647479 with Zig 0.14.1, SDL 3.4.18, SDK 1.4.350.0 headers. Same private US disc and settings, wall-clock pace timestamps, 1280x720, 3x, MSAA 2x, AF16, mipmaps, MMPX4, full section Path Tracing, traced shadows, PGXP and reflections. Experimental hardware Vulkan Ray Query enabled per child only. The regular installed game and settings are protected. Baseline compiled from scratch. One local shell environment failed to launch during a source search and the read was repeated. Early status probes while Zig was compiling found no logs or binaries until they were actually created.

## Measured baseline

From title (fresh) 59.53 / 59.06 / 59.23 FPS for 2200..3139, busy 2400..2699, soldier 2740..2799. Overall p95 17.404, max 21.668 and 3 intervals above 20 ms. Always report the actual game flip rate. Nominal period at 59.83 Hz is about 16.71 ms. GPU timestamp runs use the 2170 checkpoint loaded at frame 800. Base 59.39 / 58.64 / 59.21, p95 17.624, max 24.897 and 5 above 20. CPU 11.665 / 14.923 / 12.516 ms. GPU pass sums 16.045 busy, 17.002 near, including 3.443 direct, 3.377 reflection, 3.269 path, 3.169 world and 0.999 panel. Sums of timed passes exclude copies, submission and gaps. All route comparisons use the same 839819 draw workload including 464441 busy and 50242 near.

## Diagnostics

Perf sampled only the child game with symbols, 881 Hz CPU clock, delay 14200 ms and frame limit 2500. Excluded from frame-rate comparisons. 4.56% of samples in rtp, 4.36% in ALIEN_80030E68__orig, 3.69% pgxp_alu, 2.97% memcpy. At 2363/2364 baseline thread CPU 20.644 / 18.791 ms. No frequency overrides, no input injections outside the test process. Diagnostic air separated the light shafts loop. 59.42 / 58.83 / 59.07, reflection 3.403 near, no convincing gain. Rejected.

Recognize a single entry lw/nop/beq-or-bne/nop loop with stable base, no substitutions, no register or bus side effects beyond reloading the same word. Only on a taken back edge in main RAM, account for exact whole repeats to the next event using the same fixed-point cycle count. Preserve overshoot and fractional remainder, CHECK_IRQ, and the next load, with an ordinary loop for hardware reads, traces, distant events and invalid scales. The full translation regenerated all 38 units and only alien_26.c changed, one wait loop. Compiled that unit with the installer flags and reused the unchanged objects, then re-archived in source order. The new helper is static inline and unused elsewhere. Batched 59.64 / 59.33 / 59.30, p95 17.314, peak 21.305 and one above 20. CPU 11.183 / 14.754 / 11.903. Frames 2363 and 2364 used 19.984 and 17.828 ms of thread time. Windows synthetic emitter recognition and cycle comparisons with and without RECOMP_TRACE passed.

With the batched build, dual separated nearest and any-hit queries. 59.79 / 59.64 / 59.32, near GPU 16.960 ms vs batched 16.925, insufficient pass benefit to retain. Core tried faster projection tag lookup, an overflow-safe shortcut for 44-bit transforms and simpler grid ring traversal. CPU 11.137 / 14.730 / 12.421, 59.70 / 59.45 / 58.92 and five intervals above 20, rejected. Atlas cached the static MAP depth texture under exact world projection and generation matches, copied to a fresh depth page and overlaid live triangles. 59.72 / 59.46 / 59.13, p95 17.392, max 20.625, one above 20. Panel sum 0.715 busy / 0.804 near but the GPU copy is outside pass timers. Do not equate this saving to presented frame rate.

Bounds grouped faces into blocks of 64 with conservative frustum tests on top of atlas. 59.57 / 59.16 / 59.18, p95 17.417 and max 21.326, one above 20. GPU near 16.723 and CPU busy 14.997. Both atlas and bounds were dropped. The extra copying and CPU work made the end-to-end benefit inconclusive.

## Validation of ed15c80

Only the RAM loop optimization was retained. No rendering, resolution, buffering, input or clock settings were changed. Runs without GPU timestamps, screenshots or memory dumps follow. Each route covers the same 940 game frame intervals.

| Start and code | FPS | p95 ms | max ms | >20 ms | busy FPS | near FPS |
|---|---:|---:|---:|---:|---:|---:|
| Title 4c6a50f |59.53|17.404|21.668|3|59.06|59.23|
| Title ed15c80 |59.72|17.261|20.572|2|59.49|59.27|
| Checkpoint ed15c80 |59.74|17.324|20.467|2|59.41|59.25|

In the final two runs, the slowest intervals occurred at 2363 with game thread CPU 19.522 and 19.262 ms. The second >20 ms event was at 2547 from title and 2506 from checkpoint. The 60 near frames peaked at 17.677 and 17.907 ms respectively. The GPU is still close to or above budget there. Small differences between runs are subject to scheduling and power variance. This is game pace in Desktop Mode, not panel scanout or a measurement of input latency. No evidence yet of a locked 60 across the campaign. Next isolate CPU subroutines at 2363 and busy frames, then time GPU copies and inter-pass gaps around the soldier. Other rooms and Gaming Mode were not requalified in this session.

In separate validation runs, stock vs verify matched pixel-for-pixel at 2367, 2525, 2641, 2759, 2770, 2787, 2800 and 2930. Intact vs verify RAM matched byte-for-byte at 2363, 2525, 2770, 2930 and 3139. For base/batched, intact/verify, base/retest and fresh/boot all 940 per-frame flip, mixed and dropped audio counts as well as the selected perf counters and draw counts matched. Excluded audio queue fill, which depends on host scheduling. These tests do not establish equivalence for every possible disc or gameplay situation. Windows GCC 16.1 normal and RECOMP_TRACE tests, Python recognizer, git diff whitespace and RQ patch applicability passed again.

## Reproduction and evidence

Local sibling Reborn-deck-contact-20261229 contains report.html, chart.py, metrics.txt, timings.txt, consistency.txt, pixels.txt, two Windows recipes, 11 ordered Deck shell recipes and evidence.tgz. SHA256 ab46713e8e67a2d360f5f19f0f0fb9d868eee1e0cc3fe404ef3041523ded623a, 6260965 bytes. All 65 entries read back, frame pair hashes verified, local sources and scripts checked against the archive or build hashes. Shell syntax, four chart data ranges and inline JavaScript passed. Only the 2770 image pair is kept privately, with hashes for other frames and RAM. No game executable, generated guest code, disc, raw RAM or saved games archived.

Use stage-basis.ps1 from 4c6a50f on the original workstation for group.tgz, deps.tgz and vk.tgz. Use ed15c80 for windows-check.ps1 and the two updated sources. After 01-prepare.sh stage the three archives, archived helper .py and build.sh/corebuild.sh, updated recomp.h and recomp.py at the root of qa-pt39. Run 02 through 11 in separate bash sessions on the same Deck. The recipes need the local disc path in the installed game and existing AppImage. The title run selects 7.8, saves the private checkpoint at 2170, advances from 2300 and fires at 2890 with flashlight enabled. Use chart.py beside evidence.tgz. The hardware path remains experimental in a private test build. No deployment.

Before cleanup PC scratch contained exactly 21 files, 4001404 bytes. Deck scratch contained 20035 entries, 2090088030 logical bytes, including two Zig cache links, free home 22260809728 bytes and tmp 7683903488 bytes. No external input or persistent settings changed. Installer, installed game and saves remain in place.

## Cleanup

Both isolated scratch directories removed and absence verified. On Deck the file inventory digest and evidence hash matched immediately before removal. No game process remained. Installed executable, config.ini, slot-01 and slot-02 hashes matched after removal. Free bytes on Deck home 24400945152, tmp 7683903488, Windows C 21806088192 and E 30166384640. No test inputs to release. KDE accepted the requested standard logout and shutdown.

The subsequent SSH check timed out after the KDE request, consistent with the Deck going offline. A physical power indicator could not be observed. Windows shutdown is the final planned action after saving this record, without forced app closure.
