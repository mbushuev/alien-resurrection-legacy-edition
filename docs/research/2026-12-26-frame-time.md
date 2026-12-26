# Stage 3 gameplay · frame cost, a wall marking and the pistol

26 December 2026, Windows PC, starting commit 763f587, reference package
6573d5c, previous control de909a7. USA SLUS-00633, SDL 3.4.18, Windows
Release GCC 16.1 w64devkit, VS CMake/Ninja. SDL reports Radeon 880M,
Vulkan 1.4.3.3, driver 26.11.2. Processor reports Ryzen AI 9 HX 370.
Original balance, 60 Hz gameplay, 16:9, 5x internal resolution, MSAA 4x,
true colour, MMPX 4x, mipmaps, anisotropy 16x, HD pack, Lanczos,
PGXP CPU and culling, normal world depth. No changes to player settings.
C/D/E initial free bytes 23,464,992,768 / 206,632,910,848 / 50,298,372,096.
All disposable test files go in build-timing. No Steam Deck work.

## Save and rendering

The player supplied a fresh F5 at 21:55:11 in L01S01, frame 19799.
After verifying separate local copies, restored the pre-existing 18:55:09
save to the game slot at the player's request. Verified matching SHA-256
before and after. Both private backups are outside Git. Tested only on
copies. The sandbox process list did not show the interactive session,
so checked host process names and the launched package separately.

Load at frame 800 after skipping the intro, then capture frames 19821–19838.
The still view showed 6873 pixels with any channel changing by more than
five out of 255, mostly on the left. The first sampled patch on the right
missed the yellow marking, which is **behind the ladder**. Replay 15
updates of mouse input (+2,0) starting at 19820 followed by 15 of (-2,0).
In the native 2133x1200 grab, count R>45, R>1.3G, R>4B at
x=[680,1240), y=[250,640). Both the old and current reference packages
ranged from 0 to 54,051. Without world depth, 52,686–54,144. Do not
disable depth in the product. The controlled turn exposed both issues.

At native x=155, y=73, the two opaque GT4 grids had interpolated W
15.575416 and 15.575420, then 15.549386 and 15.549392. No semi flag.
Both are textured grids on the same plane. Detect coplanar grids
by testing reciprocal depth at all three vertices against recent planes.
Give a changed material within a matching plane a small ordered priority.
The 24-plane ring, relative tolerance 1e-5 and maximum 32 increments of
1/65536 are empirical limits. They avoid a general polygon offset.
Very shallow angles and more than 32 stacked material changes need further
testing. With this fix the marking held at 52,686–54,144. Unrelated
foreground occlusion stays enabled.

For the pistol count consecutive changes >8 in any channel in
x=[1540,1710), y=[945,1190). The median was 460 and the maximum 1282.
The depth-off control gave exactly the same figures. The input mesh
was constant, but a small residual tilt in the view/weapon matrix
product exceeded the previous axis-aligned threshold. A separate
render basis locked the idle model to the camera while retaining
the original basis to validate the guest transforms. The first test
gave one transformed mesh, median 19 and maximum 119. Lighting is
still live. No claim about every weapon pose.

## Frame time experiments

Use the normal check_streaming.py 7.8 route from the
[previous study](2026-12-26-stagecheck.md), omitting actor and audio
traces for unpaced measurements. Save the lead-in at 2170 in a private
directory. Reload at 800 with later inputs still scheduled. Compare
2200–2849 for the high-load interval and through 3139 for the full route.
The warm start after a restore changes the texture cache workload,
so compare like with like. Baseline 7.8 cold first pass took 11.258 ms
median, 23.061 ms p95 with 90 over budget and a 140.459 ms peak.
7.9 had 14.804 / 43.487 ms and 408 over. These were unpaced and
the host was active. One concurrent 7.8 run spiked past 220 ms
while another test and the player were active. Excluded it. Host
and sandbox sessions have different process visibility. No termination
or key injection into any player process.

A private 64-instruction sample found 6,372,696 batches across 650
updates, including 1,001,987 in the 0xA5A00 bucket, 822,658 at 0xA6000
and 613,869 at 0xA5C00. These cover geometry transforms, lighting,
packet construction and particle work. Timing samples include event
callbacks. Tried eliminating a copy of the pending PGXP load record.
Median 13.70 vs 16.33 ms on adjacent samples. Another baseline ran at
25.03 ms. Inlining the PGXP transfers gave conflicting 18.65 and 13.06
ms runs against 16.62 ms. No isolated claim of improvement from that
trial. GCC rejected LTO in this distribution. Restored the Release
flags. A trial header initially missed stddef.h. The trial counter code,
triangle logging and per-instruction sampling are excluded from release.

The cache can prove an entire blend or solid pass empty by looking at
the original decoded texels. MMPX uses only those values and the shader
gets coverage from level zero. Mixed or unknown textures retain both
passes. This reduced submitted draws from 826,070 to 815,421, peak
1847 to 1704, in the 650-frame restore. Clearing depth in the same pass
as queued non-depth work reduced render passes from 1950 to 1300.
Before/after that extra clear optimization all 16 PNGs matched exactly
at 2242,2280,2332,2365,2390,2410,2450,2477,2532,2560,2610,2660,2700,
2740,2780,2820. Comparing to the original executable also includes
intentional changes to the weapon pose and depth. The 1480 game,
1461 actor, 917 weapon and 1480 audio records were identical in all
three tests, including startup and the last refresh.

## Timed comparison

The new --pace-test shares timing code with the windowed player. It
runs the full GPU display pass offscreen at 1920x1080 and drains a
44.1 kHz stereo queue with SDL dummy audio. It excludes scanout,
window composition, display blocking and physical sound hardware.
Work is host time through submission, including stalls. It is not a GPU
timestamp. A flip is a change of guest display buffer. The samples count
new buffers, host frame cost and host intervals separately. NTSC target
is 33,868,800 / 566,107 = 59.83 Hz, with 16.715 ms per refresh.

Use Python 3 and Pillow. Replace EXE, CUE and TEXTURES with absolute paths
to the executable, the USA cue and the package textures directory. Use
a fresh output directory for each run. The temporary directories contain
private data. The optional arrow state must be the player's local copy.

```sh
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES cold 7.8 --save-lead
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES warm 7.8 --state cold/lead.state
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES corridor 7.9
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES hatches 8.4
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES level1 1.1
python -B tools/validation/check_frame_time.py EXE CUE TEXTURES ladder arrow --state arrow.state
```

[Per-run statistics](2026-12-26-frame-time.csv) cover 940 refreshes,
939 intervals. For the control, use 763f587 with only the timed display
harness from main.c and render.h, plus ensure_offscreen, render_benchmark
and the offscreen allocation refactor from gpu_hw.c. Use the same
7.8 lead-in from refresh 2170 in each trial. The optimized candidate
included all renderer and interpreter changes before the AI changes.

The first run (pace1) in the sandbox reached just 42.338 FPS.
The first host run reached 59.448. A concurrent interactive game made
the next pair of host comparisons noisy, 46.985–59.047 FPS. Retained
these rows for context. After the player closed the game, ran the same
sequence outside the sandbox at normal priority with no other tests.
All four child processes exited cleanly. The wrapper's final process
lookup found no game and returned status 1.

| L07S08 | FPS | p95 work in ms | Over budget | p95 interval in ms | Longest in ms | Min. audio frames |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Control 1 | 58.316 | 20.822 | 273 | 21.068 | 26.616 | 231 |
| Candidate 1 | 59.828 | 15.036 | 13 | 17.131 | 24.317 | 1243 |
| Candidate 2 | 59.828 | 15.976 | 34 | 17.190 | 23.910 | 1292 |
| Control 2 | 59.441 | 19.522 | 209 | 19.732 | 26.775 | 231 |

All four produced 939 flips with no mixer drops. Candidate runs used
1971 passes and 912404 draws, controls 2911 passes and 941388 draws.
The improved average still includes some late frames.

For the full sequence of 33 ladder frames the reference yellow count
was 0–54,055, candidate 52,686–54,190. Changed pixels in the pistol
region had median 372.5 vs 12.5 and peak 1282 vs 119. All 33 transformed
meshes matched one another in the candidate. A nonzero bob phase still
uses the animated pose. Idle correction fades from full at a maximum
matrix difference of 0.25 to none at 0.5. These limits are empirical.

## Live comparison and attack logic

Repeated four 100% runs with a private copy of DuckStation
0.1-13381-gc9c53b00c, local scph5501, Vulkan 4x, PGXP CPU and culling.
Used the [encounter procedure](2026-12-26-encounters.md), including the
two start fields and the same input sequence. Released keys in the
test window and exited the test instance. No changes to the installed
emulator. Compare action transitions and HP using level ticks, since
host refresh numbers include different boot times.

| Route | DuckStation | Legacy |
| --- | --- | --- |
| 7.4 first two HP losses | 2477, 2835 | 2512, 2736 |
| 7.8 soldier slot 29 | 6/13 at 1096, first HP loss 1135 | 6/13 at 1084, first HP loss 1127 |
| 7.8 next transition | 7/14 at 1219 | 3/9 at 1204 |
| 7.9 warrior slot 7 | 352 at 1121, first HP loss 1154 | 352 at 1122, first HP loss 1147 |
| 7.9 second strike | 352 at 1199 | 137 at 1203 |
| 8.4 first five HP losses | 1494, 1624, 1683, 1877, 2076 | 1496, 1624, 1680, 1880, 2080 |

Two pursuit bytes in the type 21 controller, offsets +7 and +8, were
counting down at update rate. Retain the guest decrement when crossing
a three-refresh boundary and preserve byte wrap and reload. At tick 1172
the reference read 60/196, old 52/66, new 57/192. At 1242 it read
32/168, old 43/16, new 33/168. Correcting these timers alone leaves a
different second attack. Other captures also showed varying choices.
Added a live check for both bytes. The initial standalone test carried
over a three-refresh step from an earlier case. Resetting that fixture
to one fixed the check. Direct shell redirection of the GUI executable
produced an empty log once. Repeated with a waiting Python subprocess.

On 8.4 the second leap used to hit the ceiling at Y 351.97 on tick
1643. DuckStation reached Y 278.65 on tick 1655. Both games register
a hit on the way up at 1624. The live original then spends part of
the ascent advancing two refreshes per update. Restored a private
state from frame 2780 and compared RAM on either side of tick 1624.
One byte scan attempted to print a NumPy slice as hex and failed.
Converting to bytes showed a 0x0f00 halfword at 0xa48a0 after the hit.
The USA player damage routine at 0x51af8 calls 0x518d0, setting the
halfword to 4096. It decays by 256 at 0x519bc. This is a useful
indicator of the hit window, not a way to predict GPU load.

Reuse the two-refresh leap integrator on ascent while that effect is
active, within the 64-unit close attack radius of a hatched survivor.
The first trial reached 292.52 on tick 1655. Added a zero horizontal
push guard to leave travelling leaps alone. There is still a 13.87-unit
height difference. Other damage while a survivor is directly overhead
can also enable this approximation. No change to the HP routine,
clock, random choices or attack IDs. At later contacts timings can
still diverge, including 2256 vs 2276. Continue with the approach angle,
the collision normal and the guest action choice before the next swing.

The eight-slot viewmodel run passed with one stable idle root and
one transformed mesh per slot across 90 mouse-turn frames each.
PGXP, cache, Legacy clocks, the ten depth/blend columns, site words,
inventory, beacon, full object pool, speech IRQ and breath checks passed.
See [validation commands](../LEGACY.md).

All nine live walks passed. The frozen replay from 3100 failed its
single-refresh position check. Stock slot 13 had just inflicted damage
at tick 1561. It still had 0x0b00 feedback at 1565. In isolated actor
replays the outer loop that drains feedback never runs. Replaced that
fixture with the next unimpeded jump in the same walk at 3278, with
an explicit zero-feedback assertion. It matched positions and velocities
for 55 ticks including a 245.517-unit rise. Kept a separate live
assertion for the second jump under active feedback in both balance modes.
Both modes reached 292.52 on tick 1655. The other four measured peaks
remained 351.97. The 13 other controlled motion cases passed, including
the warrior hit at 20 and all seven joint comparisons.

## Windows package and cleanup

Built the interpreted x64 Windows package with tools/build_windows.ps1,
Release, version 0.1.0-dev (c7d389e233d4), in a new directory beside
the previous package. SHA-256 for the stripped executable is
`A43D6191AC2F58EFAAFF1EC9B76D95D07356E3E6072F984F522D19739B6BC48D`.
The SDL3 runtime matched the existing package.

The pkg rows in the CSV refer to the packaged executable. A separate
interactive executable from arle-proto opened at 22:39:22, during the
first benchmark, and was still running after the fourth. Host power
plan reported Silent. Left it and that window unchanged. These results
include contention and cannot serve as isolated comparisons.

| Package | FPS | p95 work in ms | Intervals above 25 ms | Peak interval in ms |
| --- | ---: | ---: | ---: | ---: |
| 7.8 from lead-in | 55.756 | 25.603 | 59 | 42.378 |
| 7.9 cold | 57.912 | 22.164 | 28 | 110.709 |
| 8.4 cold | 59.828 | 6.747 | 0 | 24.246 |
| 1.1 cold | 58.941 | 9.418 | 1 | 252.504 |

The 1.1 peak was refresh 2945. Both 2944 and 2945 submitted 68 draws,
no cache uploads. Work before present jumped from 5938 to 251944 us.
The previous audio queue contained just 4178 frames (95 ms), so that
pause could exhaust the buffer despite no reported mixer drops.
The trace is insufficient to identify what blocked that thread. The
first-level walk is a repeatable forward input, not a reconstruction
of every action in the player's explosion scene.

The packaged 33-frame arrow run gave 52,686–54,190, median 12.5 and
peak 119 for the pistol region. It passed the mesh assertion. Pillow
reported a deprecation warning. The validator now uses get_flattened_data
when available. Reprocessing those same images returned identical values.

The CSV also flags short_queue_intervals. An interval is flagged if
its duration exceeds the preceding queue at 44,100 Hz by over 1 ms.
It is an estimate. It ignores resampling, backend buffering and samples
mixed during the interval. On the isolated 7.8 pair the controls had
140 and 38 such intervals and both optimized runs had zero. The busiest
isolated frames clustered around 2365–2371. The later packaged runs
had 172, 45, 0 and 2 flags in table order. The retry guard saw the
interactive copy still open and skipped the repeat. Recheck all four
packaged routes with one instance, especially 2945 in 1.1 and 2888 in
7.9. Measure a real window and audio backend before claiming stable
output in the player.

Final package passed check_vanilla.py. Film 6677 refreshes with 3248
interior swaps, zero single-refresh gaps, menu gap 10, level bank gap
65, 29.9 gameplay FPS for the Vanilla sample. The expected negative
memory card tests rejected occupied, truncated, bad checksum and
protected cases. State write, read and opt-in checks passed. Rebuilt
the guest harness. Repeated PGXP, cache, ten Vulkan columns, guest
checks and Legacy tests. Full check_motion.py on the package passed
nine walks of 4600 frames and 14 controlled cases. No migration of
settings or saves. Rechecked the active quick save against the older
backup. SHA-256 still matched.

The scratch folder contained 1093 files, 2,182,985,084 bytes before
removal, including the private emulator copy, RAM snapshots, recordings
of numeric traces, captures and build products. Free bytes just before
cleanup on C/D/E were 23,399,854,080 / 206,632,910,848 / 38,421,037,056.
Other workspace activity is outside this test folder. Preserve both
save backups, existing builds, the new playable package and the
pre-existing tools/psx cache. No changes to the other working tree.

Removed only build-timing after checking its absolute path, file count,
size, link attributes, process paths, Git status and saved evidence.
Confirmed absence and rechecked the packaged EXE hash. Final C/D/E
free bytes 23,404,412,928 / 206,632,910,848 / 40,602,947,584.
