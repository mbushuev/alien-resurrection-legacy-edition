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
