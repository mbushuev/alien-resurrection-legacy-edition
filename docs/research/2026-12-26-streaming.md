# Texture bursts across the campaign, 26 December 2026

Windows PC, SLUS-00633 USA disc. Starting tree e2807fb, baseline Windows
package c47de33. Follow-up to the [first level encounter](2026-12-26-stalls.md).
Radeon 880M, Vulkan 26.11.2, 120 Hz, SDL 3.4.18, Release x64 MinGW GCC
16.1, Ninja, CMake 3.31.6, Python 3.10. Legacy 60 Hz with original balance,
16:9, 5×, MSAA 4×, MMPX 4×, mipmaps, 16× anisotropy, Lanczos, HD packs,
PGXP CPU and culling, true colour. Private work under build-sweep. Free
bytes on C/D/E at start 24,665,419,776 / 216,388,145,152 / 42,983,309,312.
No Steam Deck. Same matching SDL SDK as the earlier study.

## Two distinct failure modes

The previous fix increased the count of independent regions and already
applies across the game. With it, none of the 75 short section routes
showed eviction loops in the measured window. However, 21 routes needed
more than 64 first-use uploads in a single refresh. L07S08 requested
352 at 2365, L07S09 requested 261 at 2463, L01S03 requested 209 at
2339. Each new region can need CPU decoding and two MMPX passes, GPU
object allocation, a transfer and mip generation. These bunch up even
if the working set fits in the cache.

In the first hardware pass L07S08 took 101.1 ms at 2365 and L07S09
148.5 ms at 2463. L05S06 and L08S04 peaked at 30 and 12 new regions
respectively. This overlapped other local sessions including the player.
These costs are noisy. The sandbox could not query hardware counters.
The host counters confirmed concurrent sessions after reformatting the
first query's clipped columns. Stopped the series at the next exclusive
test folder to avoid more GPU contention. First guard arrived after
L07S08 started, second stopped before L09S06. No other session was
interrupted. The first log parser counted padding as a field. Splitting
after the tag fixed it.

## Renderer change

* Skip empty clipped bounds before looking up or submitting textures.
  The scissor already excludes these draws. Cache keys now ignore blend
  flags and redundant palette bits. Draw state retains the original bits.
* Maintain a free list and a doubly linked LRU list alongside the hash
  table. Allocation and oldest selection no longer scan all 2048 slots.
  The 64 MiB payload cap and CPU/GPU ownership rules still apply.
* During USA Legacy 60 Hz gameplay the hardware VBlank hook replenishes
  the upload allowance. Never evict a region used in this or the preceding
  refresh for another key. When demand exceeds capacity, leave the active
  set intact and sample other draws from current PS1 VRAM.
* Allow up to 64 new regions and 524288 magnified pixels per refresh.
  The first region may exceed the pixel allowance to avoid starvation.
  Small draws stop at 56 or 393216 pixels to reserve capacity for the
  weapon and for large projected bounds. The reservation is shared, so
  either class can stop earlier. Geometry is still drawn. During a burst
  some surfaces can use the native sampler for a few frames. A sustained
  over-capacity view can keep some regions on that path. Retry only when
  requested again, using the current VRAM and palette. Never use pixels
  queued before a write. No game timing, input or audio changes.

The first candidate used one allowance for all draws. It reduced peaks
but postponed filtering on the moving doors at L01S03 and L07S09.
A temporary census log recorded projected bounds and UV extent when
uploads or deferred requests increased. At 2341 the door triangles
spanned up to 171×188 native pixels. At 2465 the other door included
36×36 patches. Reserve space for bounds of at least 1024 square pixels
or 64 pixels along either axis. On L01S03 at 2342 this reduced differences
from 1,053,888 to 811 RGB pixels out of 2,559,600. At L07S09 refresh
2466 the count fell from 315,708 to 22,171. At L07S08 the ten sampled
images matched exactly with either allowance. The improvement trades
a short delay on smaller surfaces for steadier frame cost.

The expanded [cache unit test](../../tools/validation/test_texcache.c)
passed with `gcc -O2 -Wall -Wextra -Isrc/render tools/validation/test_texcache.c src/render/texcache.c -o test_texcache`.
It exercises aliasing, priority, changed data during saturation, oversize
uploads, free-list reuse, slot and byte limits. With 2048 live keys
in repeated scans of 2049, all 2048 remain cached. An idle key can be
evicted after it falls out of the protected interval.

## Reproduction

Use an empty output folder per pass. The [route runner](../../tools/validation/check_streaming.py)
applies a destination to the in-memory new-game selection at 874. Cross
at 865 and 1920, full forward from 2300, R2 at 2890 and 3230 if reached.
For a real Vulkan replay use the interpreted Windows executables. Use
the same textures directory for both builds.

```sh
python -B tools/validation/check_streaming.py OLD game.cue assets/textures build-old 7.8 7.9
python -B tools/validation/check_streaming.py NEW game.cue assets/textures build-new 7.8 7.9 --reference build-old
```

For coverage use `all --stop 2920 --jobs 3` in place of the two sections.
Every test uses an isolated --save-dir. Compare 2200 through 2919, 720
refreshes per section. The reference option checks game, actor, inventory
and AV rows exactly. Creating a STOP file under the output directory
prevents starting further children. Timing takes a separate, single-run
test. Never use concurrent probe times as real frame measurements.

### Section inventory and probe

The ISO root lists PACK.BIN rather than individual WAD names. Following
the local re_specs analysis, read the PACK directory at LBA 364. Its
first little-endian word gives the count and each 20-byte entry has
a 12-byte name, size and byte offset. Ten campaign section-zero files
contain shared data. Of the 86 nonzero candidates, 75 have a RAT room
and actor chunk. Eleven are empty 2048-byte entries. The initial scans
attempted these and the game called exit(0) before the measurement,
correctly rejected as missing perf rows. The runner now enumerates only
the 75 real sections. Empty entries were L01S05, L01S06, L02S06, L03S06,
L05S11, L06S11, L07S10, L08S07, L09S12, L11S10 and L12S07.

For the faster pass use the [local probe generator](../../tools/validation/make_stream_probe.py)
on the baseline and candidate trees. Copy the two validation scripts
to the older tree if needed. It copies tracked build inputs to a fresh
directory and substitutes counters for presentation, GPU allocation,
readback and MMPX work. The probe keeps the real texture requests,
clipping, cache logic, CPU VRAM writes and 4× dimensions. Run only
with the supplied headless command. Its counters are estimates when
the GPU shadow or replacements matter. Never ship this build.

```sh
python -B tools/generate_local.py TRACK1 build-local/gen
python -B tools/validation/make_stream_probe.py build-local/probe-src
cmake -S build-local/probe-src -B build-local/probe -G Ninja -DCMAKE_BUILD_TYPE=Release -DGAME_CODE=recompiled -DGAME_GEN_DIR=ABSOLUTE_GEN_DIR -DCMAKE_PREFIX_PATH=SDL_PREFIX
cmake --build build-local/probe --target AlienResurrectionLE
```

Keep SDL3.dll next to the executable on Windows. The probe first
failed to configure without test_guest.c, then to link resources
without AppIcon.ico. Both are now copied. With GAME_CODE=interpreted
the L07S08 control matched all 3228 Vulkan records for uploads,
evictions and resident KiB. Private recompiled probes also matched
the two section totals on L07S08 and L07S09. They can differ in guest
cycle scheduling, so only compare like engines. Reused the identical
generated game and ImGui static libraries for repeated local builds.
No extracted code, saves, screenshots or raw traces belong in Git.

## Results of the paired section scans

The overlap of concurrent workers makes their timing columns unsuitable
for FPS claims. Retain the workload and state comparisons.

* [All refreshes](2026-12-26-streaming-full.csv) covers the menu and
  load from refresh 2 through the final complete perf record for all
  75 sections plus five earlier movement tests. The two versions matched
  on 230,140 game rows, 92,648 actor rows, 132,627 inventory rows and
  230,140 AV rows. This checks audio timing and counters, not PCM.
  Peak uploads across the runs fell from 544 to 64 per refresh. Across
  75 unique sections, 62 exceeded 64 at least once before, zero after.
  There were 22,629 uploads before and 19,621 after. No evictions in
  either set. The guard against cyclic eviction was tested separately.
  231 refreshes had at least one deferral. The longest sequence was
  nine refreshes. A sequence can involve several independent surfaces.
* [Movement windows](2026-12-26-streaming-sections.csv) show 352 to 60
  for the standard 2200–2919 interval. The extra 1600–2259 interval
  peaked at 415 before and 63 after. A narrow window can include more
  uploads after moving work past its start. L09S09 uploads went from
  25 to 168 inside that window and 288 to 262 over the full run.
* In four routes actors killed the player before the movement command
  and a fifth barely advanced. Repeat both versions with
  `3.4 6.4 11.4 9.8 9.9 --early --stop 2260 --jobs 2`. These use full
  forward from 1610 and a turning input from 1700 for 75 refreshes.
  All five moved, with 94–564 unique positions. One validation call
  accidentally compared the interpreter package to the recompiled
  control and correctly failed on instruction scale and audio sample
  batching. Repeated both probe-to-probe and package-to-package. All
  five pairs passed in each case. Each engine agreed on the peak counts.
* To reproduce the complete table, run
  `python -B tools/validation/compare_streaming.py OLD NEW OLD_EARLY NEW_EARLY`
  with the four probe output folders. Its output matched the independently
  collected table. The test only covers short routes at each entry. It
  does not walk through every room, event, camera angle or transition.

## Packaged Windows verification

Release interpreter fc1bd5bed892, all 12 package files checked. EXE
SHA-256 `d88c747ce42d85b2dc2975ee9c764c634f29637ced7a193145dd0d576f53282c`.
`python -B tools/check_vanilla.py EXE game.cue build-sweep/van` passed,
including intro (6677 refreshes, 3248 interior swaps, zero single-refresh
gaps), card protection, level entry, save and restore.
`python -B tools/compare_timing.py --check` passed against stored
references. No new DuckStation capture was used for this host issue.

For the private L01S03 state at 32867, use the same common graphics and
trace options as the runner. Omit the destination changes, Cross at 1920
and R2 presses. Add --show-fps --load-state 750:../later.state
--stick 32880:570:128:0:128:128. End at 33100 for image checks and
33150 for paced runs. The later save replaced the earlier 19391 state
during normal play. Only test copies were read by the test executable.
The first candidate reduced the 32888 burst from 168 to two uploads.
In separate unpaced tests under contention there were still 113 and
131 over-budget frames respectively out of 698. These cannot isolate
the texture cost from unrelated load.

[Image checks](2026-12-26-streaming-images.csv) use separate --shot
F:frameF.png captures, with F from the table. Use the same scripted
section commands through four refreshes after the last requested shot
for L01S03 and L07S09. For L07S08 stop at 2420. The comparison uses the
production interpreter code, including the final package for the later
save. Compared RGB pixels at 2133×1200. All eight later-save and ten
L07S08 images matched exactly. Five of ten L01S03 entry images and
nine of fourteen L07S09 images matched. The remaining ten had maximum
per-channel deviation 16/255, at most 29,644 differing pixels in one
image, mean absolute channel error below 0.017/255. All four replay
pairs matched on game, actor, inventory and AV traces. Temporary
filtering differences are possible while a surface is being prepared.

## Timed Vulkan and WASAPI checks

The [timing table](2026-12-26-streaming-paced.csv) includes each test
and its whole measurement window. The [event samples](2026-12-26-streaming-events.csv)
include 10 refreshes on either side of the control spike, the slowest
refresh, minimum queue observations and all costs above 16.715 ms.
A burst cost is the measured time on the same numbered refresh as the
old upload spike. A maximum is the worst cost anywhere in that window.

Use the [silent test patch](2026-12-26-stalls-silent.patch) on separate
copies of e2807fb and fc1bd5b, interpreted, with SDL_AUDIO_DRIVER=wasapi,
--play replacing --headless and --show-fps. The patch sets only the
test stream's gain to zero and hides the non-focusable window. The
released package is unpatched and has normal sound. One run at a time
after the census. No global inputs, volume or settings changes.
Cost includes host work and presentation waits, excluding limiter sleep.
Queue depth is sampled in stereo sample frames divided by 44.1 for ms.
This test measures buffer headroom and game cadence. It cannot certify
what a listener hears or rule out underruns between samples.

* room uses the later player save. At 32888 the cost fell from 19.59
  to 7.92 ms with 168 vs two uploads. Whole-window median rose from
  6.02 to 6.27 ms. Each version had one late frame and a minimum queue
  of 33.38 ms. The candidate's longest frame was 18.59 ms at 33098.
* early uses L03S04 with the earlier movement flags, stopping at
  1890. At 1625 the cost fell from 81.44 to 21.61 ms. The minimum
  queue rose from 6.96 to 36.92 ms. Over-budget count fell from nine
  to three in 290 refreshes.
* ambush also enters L03S04 but omit the second Cross and stick input.
  Stop at 2220. The encounter occurs at 1945 with 550 uploads in the
  control, distinct from 1982 with 544 on the normal probe route.
  Cost at 1945 went from 88.51 to 27.00 ms with 60 uploads. The control
  also waited 143.75 ms in presentation two refreshes later. Its
  longest total frame was 167.87 ms. The first second spanning the
  burst improved from 46 fps at 77% speed to 59 fps at 99%. The total
  count above budget increased from 15 to 25 and the minimum queue
  was only 7.78 ms after the change. The runtime varies CPU scale under
  pressure. Only the scale column of the game trace differed for the
  last 70 refreshes, starting at 2151. Player and actor data matched.
* soldiers enters L07S08 on the standard route, stopping at 2580.
  At 2365 the first pair took 50.00 vs 19.70 ms, with 352 vs 56 uploads.
  The candidate also suffered 210.57 and 57.16 ms at 2326 and 2558,
  both dominated by host work with zero uploads. The queue briefly
  fell to 0.16 ms. In an immediate repeat the same two stalls did
  not recur. A different slow interval included 92.18 ms at 2372
  with 79.72 ms spent in presentation. A one-second reading reached
  48 fps at 79% speed. No root cause established for these intermittent
  pauses. A single desktop GPU counter snapshot before a reverse-order
  retest showed no other 3D load above 3%.
  In the reverse-order retest the new build took 20.03 ms at 2365,
  the previous build took 49.21 ms. Maxima across the full window
  were 23.81 and 49.21 ms, and minimum queues were 40.52 and 19.50 ms.
  Both reported 60 fps at 100% in the one-second samples. The new
  version had three frames over budget versus one in the old version.

The cap addresses peak texture work across levels. It does not bound
whole frame latency. If stutters persist, distinguish waits in swapchain
acquisition and fence completion from long CPU intervals on a foreground
replay. A blank GPU counter sample cannot rule out competing processes
or driver stalls. No timing claims for unvisited rooms or other platforms.

## Preservation

Verified the tracked code, probe and comparison scripts, complete-route
and interval CSVs, event samples, image hashes and this report. The
complete comparison tool regenerated the 80 rows exactly. The standalone
local section chart uses the complete-route results. Its ten selectors
cover all 75 sections. The current save hash still matches our private
copy. Preserved the original Windows folders and profiles. Before
cleanup, build-sweep held 1,663 disposable files totalling 1,421,160,228
bytes. C/D/E free bytes 24,662,159,360 / 215,957,917,696 / 41,470,246,912.
Two Python bytecode files under tools/psx predate the work. Test-only
copies of the runtime, private generated code, state copies, logs,
readbacks and binaries are confined to build-sweep.

All test processes exited. Verified the expected path, no links, no
tracked files and exact sizes before deleting build-sweep. Confirmed
its absence and the unchanged delivery hash. Free C/D/E bytes after
cleanup 24,662,151,168 / 215,849,762,816 / 42,890,276,864. No outstanding
test artifacts on the PC.
