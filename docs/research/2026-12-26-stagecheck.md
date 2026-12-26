# Stage 3 · hatching, lift restores and world occlusion

Windows x64, 26 December 2026. Started on vanilla-restoration c92c9357
with local release de909a7. PC only. Initial free bytes C/D/E were
23,489,093,632 / 206,632,910,848 / 50,324,852,736. Used the same private
USA SLUS-00633 cue and Track 1, VS CMake and Ninja, w64devkit GCC,
SDL 3.4.18 and portable DuckStation 0.1-13381-gc9c53b00c as the earlier
[encounter study](2026-12-26-encounters.md). All scratch files went
under build-stagecheck. Left installed games, settings, quick saves
and cards alone. No game code, RAM, images or disc data in this report.

## Reproduction

Use fresh output directories. Run the normal Release build and the optional
legacy_guest_test target. For a separate, local recompiled build first run
`python -B tools/generate_local.py TRACK PRIVATE`, then configure CMake
with `-DGAME_CODE=recompiled -DGAME_GEN_DIR=PRIVATE`. Regenerate after
changing the site list. The local generator reported 1767 and 302 functions
and 29 and 2 warnings respectively. The two binaries verify the same USA
site words. Only the interpreted engine is packaged.

```text
python -B tools/validation/duck_encounters.py FRESH_PORTABLE CUE DS 84 78 79 74
python -B tools/validation/duck_encounters.py SECOND_PORTABLE CUE DETAIL 84 78
python -B tools/validation/check_panels.py EXE CUE TRACK RIDES --restore --jobs 4
python -B tools/validation/check_viewmodel.py EXE CUE TURN --jobs 3
legacy_guest_test --depth
legacy_guest_test TRACK
```

The two 100% DuckStation captures used the exported RAM of a new instance,
the local scph5501, Vulkan 4x, PGXP CPU, culling and perspective correction.
Keys were sent only to its own window, then released. A repeated capture
first hit the clean-directory guard. An incomplete second copy was missing
qt.conf and could not create the window. A fresh copy including qt.conf
completed the repeat. Compare by the guest level clock A49C4. The reader
may observe different points within one update. No live HP, RNG, position
or attack writes in those encounters. The port walks use the same commands
as check_motion.walk, with the original balance unless indicated.

## Lifts, control and save compatibility

[All 50 panel results](2026-12-26-stagecheck-panels.csv) cover 43 linked
rides and 7 unlinked controls. Positions are injected at the switch and
11 hazardous entries use extra HP. The return fixture rides down first.
Save at use +40, load at +365, including the second R2 press, compare the
overlap and still test arrival and movement. For linked rides the transfer
flag has to be set at the save. The originating panel can disappear by then.
An initial assertion on that panel failed at 0102-08. Replaced it with a
check of the active transfer in the player's current room.

The first interpreter sample passed 0302-19 and 0804-12. Restoring
0302-22 changed the CPU scale on 64 refreshes, then Y by 81/4096 on
one refresh. The runtime carried a future load estimate back in time.
Restoring the scale, peak work and step-down count solved that case but
two of 50 recompiled probes still changed the scale on refresh 2266
(0501-09 and 0501-10, 8 vs 7). The VSync save point can occur inside
the work interval. Saving elapsed cycles in that interval fixed both.
Host load limits stay local. The TIME record still occupies 1048 bytes.
Its low two bits in the old card word keep the same meaning. A zero
scale in an old save selects the configured baseline.

Reran the three interpreted probes and all 50 recompiled fixtures.
All 16,250 overlapping game records and the corresponding lift and
weapon traces matched. All routes finished mobile with at least 103
distinct X/Z pairs. Also loaded an old 0302-22 state in the new
interpreter and a new one in de909a7 at frame 2050. Both resumed at
2230 and reached section 3 with 136 distinct positions and identical
final X/Y/Z (1569625, 2449455, 587469). These tests cannot exclude
softlocks in arbitrary story, inventory, combat or interrupted I/O states.
The full sweep used the timing fix before adding the new hatch checks.

## Transparent geometry

World occlusion now tests tracked world triangles with real view coordinates
or a reconstructed grid, including those marked semi-transparent. Sprites
with an estimated Z stay outside this path. Opaque texels of a mixed
texture still write depth. Blended texels only read it. Sorting two
blended layers still follows guest order. The experimental extended
setting keeps its existing behavior.

Compared de909a7 and a no-bias trial on 1.1, 3.2, 6.7, 7.8, 7.9 and 8.4.
Use the normal walk with Vulkan 2x, 4:3, nearest, dithering, PGXP CPU and
culling, --trace-pgxp and shots at frames 2280, 2332, 2400, 2510, 2600,
2660, 2700, 2740, 2780, 2820, 2880, 2950, 3000, 3040, 3100 and 3140.
An initial shot script used CLI strings as Python and failed before
launch. Corrected it and read the 96 pairs as 640x480 RGB pixels.
Four 1.1 views, two 7.8 views and one 7.9 view had changes over one
channel unit. The other 89 matched within that threshold. In frames
2280–3140 eligible semi-transparent triangles numbered 241765, 105295,
0, 33909, 48482 and 614 in the above route order.

The 1.1 blood decal vanished at frame 2600. Count red-dominant pixels
(R > 25 and R > twice G) in x 0..170, y 398..479. Baseline 1814,
no bias 0. Bias 1/1024, 1/256 and 1/64 recovered 1873, 1872 and
1868 respectively. Kept the smallest tested offset. Multiplying all
perspective weights by the same factor preserves their ratios. It can
still affect very close intersections. Inspected frames 2510 and 2600.

The independent --depth fixture renders synthetic triangles on the actual
headless Vulkan backend, scale 2, one sample, and reads back VRAM.
Near/far RGB555 pairs were 7c00/001f, 3c0f/001f, 3c0f/3c0f,
3c0f/3c0f, 7c00/7c00, 7c00/7c00 and 03e0/03e0. They cover crossing
opaque and blended surfaces, a near-coplanar decal, a sprite, two
blending paths with no depth writes and one solid texel that must
block the subsequent draw. No claim about every material or API.

## Mouse turns

At 16:9 Vulkan, 45 horizontal then 45 vertical mouse samples per weapon,
the old integer root had 78/82/77/77/74/78/72/79 distinct positions.
The corrected root and the hash of transformed Q12 vertices each had one
value in all 90 frames of every slot. Counts per frame were
420/525/681/525/1134/570/651/783. Input hashes were constant too.
All sampled idle meshes used the root transform. No separate child
transform was observed on this route. Firing-window mesh counts were
32/37/37/12/1/52/10/54. Slot 4 had no visible change in that window.
This check concerns stationary turns, excluding walking, hit reactions,
all other actors and final texture sampling.

## Combat and animation

The often quoted 73 tick difference (1561 vs 1488) compared two modes
of the port. Both new real DuckStation walks show movement at 1066,
first damage at 1494 and identical HP sequences for 8.4 and 7.8.
The port previously had 1072 and 1488 in 8.4. The start of a leap,
first contact and first control are different events.

| L08S04, level ticks | DuckStation | de909a7 | Updated Legacy |
| --- | --- | --- | --- |
| First / second hatch | 109 / 226 | 109 / 232 | 109 / 226 |
| First movement | 1066 | 1072 | 1064 |
| Both ejection peaks | 651 | 651 | 651 |
| First combat apex, absolute Y | 351 | 185 | 351 |
| First four attack entries | 1435–36, 1615, 1815, 2015–16 | 1474, 1654, 1834, 2014 | 1434, 1614, 1814, 2014 |
| HP drops 1–4 | 1494, 1624, 1683, 1876 | 1488, 1664, 1888, 2064 | 1496, 1624, 1680, 1880 |
| HP drops 5–8 | 2076, 2276, 2476, 2604 | 2208, 2384, 2608, 2784 | 2080, 2256, 2440, 2616 |

The mean absolute difference over the first eight losses fell from
123.875 to 10.125 ticks. The maximum fell from 205 to 36. Normal
still spends 491 HP per contact, optional balance 410. The port's
ninth loss is at 2800. The external sampler exits on death, so its
last positive HP sample at 2659 is not an exact death timestamp.

Both eggs reach the open phase independently. Egg slot 5 reaches state
3 at tick 224 in both engines. Its +342 counter is 7 in DuckStation
and 1 in the port. The update at 80650 polls the callback on zero,
so two missed refreshes in the original alter the poll by six ticks.
That delay let the other runner begin a spurious leap at 294. Polling
during each of the four quarters separately produced 225, 226, 227
and 228 for the second launch. Kept the second quarter as an additional
opportunity to call the normal allocation logic. This is a local
approximation for the forced opening, independent of absolute tick or room.

Changing the poll alone cost an entire idle animation, with the next
attack at 1554 and first loss at 1568. The 60-update target search
missed the end of immunity. Test-only writes to the search countdown
at refresh 2850 to let the next check occur at 1363, 1376, 1395 or
1404 all restored movement at 1414. Tried a two-tick scan during
pursuit, idle and both in the forced opening. All worked. Kept pursuit
only, which yielded a scan at 1372. No countdown injection in the port.

The footstep countdown shares the guest random sequence with attacks.
Before the egg change, toggling sound and steering after implantation
alone kept first damage at 1488. Passing the original contact counter
directly instead killed the player at 2026. After the egg and scan
fixes, normal post-implantation sound gave a long leap at 1434.
With the old two-refresh integration that leap stopped at Z 3691 and
missed. Restoring the single-tick impulse reached Z 3911, Y 351.
Restoring single-tick steering as well recovered the next two attack
starts. The callback moves between +176 and +180 during a jump.
An initial check of +180 alone lost the first long leap. Checking both
and requiring a dynamic type 19, no template and implanted player
keeps this behavior separate from placed enemies.

The old 16-tick contact interval missed the entire 1491–1497 window.
Direct frame sampling missed that landing too. A 12-tick interval
first hit at 1680. Eight elapsed ticks recovered the first three hits
but double-counted later jumps. Sampling ascent every 12 or 16 and
descent every eight missed the second hit. The final approximation
samples every eight and allows an extra rising hit only inside the
guest's 64-unit close-attack radius. The usual vertical, head, immunity
and damage checks still run. This gate can differ at glancing angles.
The second apex is still 351 vs 278. The fifth leap begins at 2194
vs 2215, and subsequent starts can drift. No delays keyed to a level
clock, forced attack IDs or changes to the random table.

The controlled survivor replay formerly used a two-refresh reference
and failed the apex check (323 vs 351). The live original spends most
of this encounter at step 1. The updated hatch test runs the unboosted
single-step guest routine with the same snapshot and checks the entire
position and velocity history, including landing at 53. Placed leaps
and warrior pounces keep their two-step controls. Two exploratory batch
scripts failed to substitute the trial edits and repeated the baseline.
Discarded those runs and verified the actual branches before repeating.
All trial environment switches and forced timers were removed.

In 7.8, the soldier in slot 29 previously went through 3/598 and 541.
DuckStation used 6/13 at 1096 in both captures. A three-tick pursuit
reference during action 6 alone restored 6/13 at 1084 and then 20 at
1108. Slot 28 kept its 6/13 at 1036. Applying the same stride to action
7 alone kept 3/598, applying to both caused damage as early as 1063.
Extending to later actions still chose the wrong opening. The final
first loss moved from 1126 to 1127 vs 1135. Guest damage is grouped
in 36 every three ticks vs 12 each tick. Later transitions still differ
including 3/9 at 1204. The 7.9 warrior starts 352 at 1122 vs 1121
and deals damage at 1147 vs 1151. The next 137 at 1203 vs 352 at
1199 is still variable. Earlier direct references also showed 137.
The 7.4 first loss remains at 2512 vs 2477. Second loss 2736 vs
2835. Placed enemies can take different routes.

The final gameplay code also repeated the ten higher-risk panels 0302-22,
0501-09/10, 0704-18, 0708-02, 0709-16/17, 0804-05/12 and 1109-04
with all three checks passing on every restored interval.

## Performance

Use check_streaming.py EXE CUE TEXTURES OUT 1.1 7.8 7.9 8.4 --stop 3140.
Summary for [the four sections](2026-12-26-stagecheck-perf.csv) uses the
candidate interpreter with the final gameplay and depth rules. Headless
Vulkan 5x, MSAA 4x, 16:9, true colour, PGXP CPU and culling, HD pack,
MMPX4, mipmaps, 16x anisotropy, Lanczos. The driver reports a 5120x2560
VRAM target. Measure work plus presentation, in microseconds on the host,
refreshes 2200 through 3139. The 59.83 Hz threshold is about 16.715 ms.
The comparison is unpaced, without an audio device or window. It does
not measure player-visible cadence. The standard script uses below-normal
priority and actor and audio logging.

The 7.8 trace showed a 958.097 ms outlier on refresh 2422, including
954.016 ms of host work with zero texture uploads or evictions. No
such stall in the normal-priority repeats. For these repeats remove
the process priority override, --trace-actors and --trace-av, retaining
--trace-perf and the same scene and graphics settings. The 7.8 median,
95th percentile, worst and number over budget for 940 refreshes were

| Build | Median ms | p95 ms | Worst ms | Over budget |
| --- | ---: | ---: | ---: | ---: |
| de909a7 | 14.984 | 31.388 | 47.543 | 391 |
| Candidate | 14.354 | 22.136 | 27.624 | 208 |
| Private recompiled | 10.244 | 22.884 | 44.739 | 157 |
| Empty PGXP operand shortcut | 16.925 | 24.105 | 35.589 | 494 |
| Candidate again | 15.168 | 23.130 | 39.285 | 253 |

The candidate 7.9 repeat gave 12.004 / 28.835 / 36.144 ms, 226 over.
Each 7.8 capture still advanced 939 guest flips between the first and
last sample. The earlier release has different combat, so these numbers
cannot isolate a renderer speedup. Host conditions vary substantially.
Tried bypassing the PGXP ALU propagation logic on two untagged sources
while clearing the destination. It passed the standalone PGXP and depth
checks but did not show a reliable performance benefit. Discarded the
shortcut and kept the destination invalidation test. For a next pass,
profile instruction dispatch and GPU waits separately in a paced window,
including audio queue depth. Test the 7.8 attack and the 7.9 wall turn
with timing markers around 2400–2700. Sustained 60 FPS remains open.

## Windows package and cleanup

Built 6573d5c13c85261327a543908cf397c125f7157a using
`tools/build_windows.ps1 -SdlPrefix SDK -BuildDir BUILD -OutputDir DIST -Jobs 5`.
Copied the installed directory to the separate local package
`AlienResurrectionLE-0.1.0-dev-6573d5c-windows-x64`. Version reports
v0.1.0-dev (6573d5c13c85). The executable SHA-256 is
`686C6C0F73D964607F1263126883ABF20A81114370CD2E3FD6E4C744F5C2A0B5`.
The previous package remains available.

```text
python -B tools/validation/check_motion.py EXE GUEST CUE TRACK MOTION --jobs 4
python -B tools/check_vanilla.py EXE CUE VAN
```

All [nine packaged walks](2026-12-26-stagecheck-routes.csv) and
[14 controlled cases](2026-12-26-stagecheck-motion.csv) passed.
The CSV first_loss column uses run frame numbers. Use the level clock
table above for direct DuckStation comparisons. The unmodified-speed
and Legacy versions of the port still differ by 65 run frames on 8.4.
The controlled hatch replay landed in 53 ticks in both paths.
Reran the standalone PGXP test, all seven Vulkan depth checks and
the interpreted guest test for site words, inventory, beacon, full
pool, speech IRQ and breath. All passed.

The packaged Vanilla pass measured 6677 film refreshes, 3248 interior
swaps and zero single-refresh gaps. The menu read and level sound bank
gaps measured 10 and 65 refreshes. The level samples read 29.9 game
FPS under the original preset. Card import and protection, validation
of invalid inputs, opt-in flags, FPS reset, state replacement and load
all passed. Both frame 960 PNGs had SHA-256
`020BA006510B238B64FBB6E226B8395B815E2C78DDFF78AAAFF29F519CA1BA93`.
These checks do not measure perceived audio latency during combat.

All local test processes exited. The private disposable tree
`build-stagecheck` contained 2033 files, 2,013,962,059 bytes before
cleanup. No tracked files or links found. Free bytes C/D/E were
23,476,527,104 / 206,632,910,848 / 48,283,316,224. Measurements,
reproduction steps and test scripts are outside that tree.

Verified the test tree was absent after removal and the delivered
executable hash was unchanged. Free bytes C/D/E afterwards were
23,483,289,600 / 206,632,910,848 / 50,300,338,176. Kept the existing
tools/psx cache. No changes to the user's emulator or active settings.
