# Stage 3 · camera precision and encounter checks

Windows x64, 26 December 2026. Started at 206ceb664 on vanilla-restoration,
using the fc1bd5b public interpreter as the graphics control. Same local
SLUS-00633 USA disc and Windows setup as [the motion trials](2026-12-26-motion.md).
CMake 3.31, Ninja, MinGW GCC 16.1, Release, SDL 3.4.18 (local SDK with
the same DLL hash as the package). PC only. Initial free bytes C/D/E were
24,667,566,080 / 214,911,901,696 / 42,847,019,008. Temporary products,
private recompilations, a copy of the user's save, images and logs went
under build-steady. Only numeric observations and reusable tooling belong
in Git. No saves, controller settings or emulator installs were changed.

## Diagnosis

On a copy of a level 1 section 3 state (refresh 32867), the first
weapon pass at 0x20848 enters the branch ending at 0x210fc. Instrumented
the MVMVA path in the interpreter, including all 18 calls per pass for
262 frames. The first disassembly query needed string conversion of
decoded instructions. Temporary logging was removed after identifying the
sites. 0x20e1c rotates the local offset, the game truncates to a whole
world unit, 0x20f14 transforms back, 0x205d4 adds the animation root.
The camera matrix magnifies a one-unit error by as much as 8. The
rotation product is close to diag(-8,-6.4,8) when the camera and local
axes cancel. View Z has a 256-unit bias. The 32910 control root was
(261,303,212), then (258,304,214) one refresh later without pose motion.
The new PGXP copy keeps the local composition, walking offset, scale and
animation columns. The guest still computes the same integer MAC and SXY.
The original weapon collision, control input and simulation are untouched.
World view translation gets its fractional residual back only with a
matching camera origin and full transform. In two diagnostic refreshes
3774/5827 and 2908/4828 non-weapon projections used the world matrix.
Arbitrary animated object transforms cannot assume that origin.

When the GT4 guest subdivision changes, screen-midpoint UVs are inconsistent
with perspective interpolation. Carry the original UV divided by depth
through the same grid weights as position. Check packed guest UV and XY
before using fractional samples and a common atlas tile. Limit default
depth to opaque world geometry with tracked 3D positions or validated
grids. The extended depth option still accepts estimated depths and
transparent surfaces. Keep the HUD and first-person pass independent.

## Reproduction and rejected runs

Build both engines as in [Legacy](../LEGACY.md). For the local state,
use a separate save directory, headless Legacy with skip-intro,
press 865:cross:8, load-state 750:<private copy>, 33300 frames, trace-pgxp,
trace-game, trace-actors, trace-perf, trace-av, show-fps. Use Vulkan,
16:9, 5x, MSAA 4, MMPX4, texture cache, mipmaps, 16x anisotropy, HD
textures, Lanczos, true color, PGXP CPU and culling. Apply mouse
32910:40:4:0, 32955:45:0:3, 33111:90:-6:0, press 33005:r1:6,
stick 33040:70:128:0:128:128 and 33120:170:128:0:128:128.
Compare the default, --no-pgxp-depth and the previous interpreter
at 32915, 32932, 32948, 32955, 33002, 33017, 33072, 33107, 33140, 33197.
The first diagnostic yaw-only sweep used 90 samples of +4 from
32910, then 90 of -4 from 33010. Initial pose-only checks used
extended depth. Retain the private state locally for exact reproduction.

An intermediate GPU vertex extension changed the serialized line size
and made the old copy fail at the CD section boundary. Stopped three
headless tests (stable, npose, painter). The CIM query required host
permission. Serialized only the original line prefix and retried.
Two wrapper invocations (nfixed, noz) passed an unset argument and
were discarded. Corrected runs z1, z0, rc1 and before loaded the
unchanged state. Both updated engines produced identical RGB in all ten
2133 x 1200 captures. In the static root interval 32910–33002 the guest
reported 81 distinct translations, the render copy one. In the gun patch
[0.717,0.806) x [0.86,0.93), using integer-truncated boundaries, RGB MAE
relative to 32915 dropped from 6.818 to zero at 32932 and from 2.655 to
zero at 33002. Lighting changes at 32948 and 32955 still alter brightness.
The recoil patch differs by 6.831 at 33017. Depth affected 9,245 to
40,380 pixels by over one channel unit per capture. This counts changed
samples, not confirmed fixes. 52 refreshes took the near-wall path.

The first eye correction matched only about 40 vertices during active
turns, versus 3,800 when stationary. Camera setup sometimes returns
before the room view matrix is loaded. Refreshing the verified residual
when the transform changes raised the total from 330,394 to 1,453,531
corrected projections on the route. Final runs readyRC and readyRe
agreed on all 10 images, 79,732 GT4 cells, 300,394 depth submissions,
866 actor rows, weapon and player state. With depth off the same route
reported zero depth submissions. From 32868 to 33300 both had 431 flips,
318,431 mixed samples for the interpreter and 318,430 for recompiled
code. The interpreter matched the old package on all 433 AV rows.
This does not measure speaker latency. No new DuckStation capture was
used. Stock denotes ARLE with the same disc and --original-rate.

Frame cost varied considerably on this shared host. For cmpold, cmpnew,
cmpoff, cmpnew2 use the same path without screenshots or trace-pgxp.
Across 425 refreshes from 32875 through 33299, median / p95 milliseconds
for the sum of the first two cost columns were 18.24 / 29.87, 12.01 /
16.49, 13.12 / 26.39 and 15.80 / 29.95. The final duplicate had 193
refreshes above 16.715 ms versus 15 in the first updated run. Do not
infer a speedup or a locked frame rate from these runs. Use a paced
window and a quiet host for performance comparisons.

## Live pursuit and separate launch experiments

Ran check_motion.py from [the previous study](2026-12-26-motion.md) with
three jobs and fresh private generated sources. The original L07S09
scripted approach takes three stride iterations over two refreshes,
while the active combat pursuit in both L07 examples runs mostly at
step three (four iterations). The old normalization made both use
three per two. The new one scales only the signed pursuit displacement
copy by 4d / (3(d+1)) for elapsed d. It leaves the path reference and
all hit, RNG and reaction decisions alone. This is a fixed approximation
across the game. It does not reproduce variable guest workloads.

| Room | First HP loss at original rate | Previous | Updated |
| --- | ---: | ---: | ---: |
| L07S04 | none through 4600 | 4244 | 4468 |
| L07S08 | 2728 | 2643 | 2721 |
| L07S09 | 2744 | 2683 | 2743 |
| L08S04 | 3096 | 2959 | 3023 |

For sensitivity, move the 1,000-refresh stick hold from 2300 to 2280
or 2320, retaining both R2 presses. At 2280 L07S08 gave 2708/2623/2701
and L07S09 2728/2663/2723. At 2320 the triples were 2748/2663/2741
and 2763/2703/2763. L08S04 still hit at 3023 for both variants,
versus 2959 previously. The reference had no loss through 3260 on
the 2280 run and first loss at 3096 for 2320. These are first HP
changes, not the first action of an enemy.

Also tested alternate-refresh decrements at 6b2b8, 6b43c, 6b554,
6d11c, 6d198, 6dae4, 6db30, 6f084, 6f2e8, 71528 and 71668. Alone
they did not change the three main first-loss times. Added to the
stride correction they moved the warrior to 2739 instead of 2743.
Removed that experiment. The synthetic displacement check initially
used 5040, which truncates at step eight under the new denominator.
15120 is divisible by both denominators for every tested step.

In L08S04 motion resumes at 2681 stock vs 2480 Legacy. Inspection of
RAM and shots at 1880, 2220, 2340, 2460, 2510, 2660 and 2700
showed a forced black-screen sequence, player states 9 and 6, and a
180-refresh countdown that already subtracts elapsed time. The first
type-19 hatch from an egg starts at 1644 in both. Its absolute peak
Y is 633 vs 345. Stock uses step one for 53 of the first 60 refreshes.
The second hatch is mostly step two. In trial hatch, letting poses
60 through 75 use the unmodified step-one push yielded peaks 651/651.
In mix, retaining the two-refresh integration when another facehugger
was present gave 651/441 and returned control at 2716. Both trials
lost all subsequent hits through 4400 on all three input timings, so
neither ships. Sampling unscaled guest work also gave different cost
ratios for the two engines, about 0.60 vs 0.81 near launch. Do not
derive gameplay from host throughput. Investigate the collision and
attachment target after hatching separately from normal leap motion.
At 4210, HP is now 168 on both default walks. Optional balance left
816 HP. The first loss was 491 default and 410 with balance.

All 14 frozen motion cases passed including the melee hit on tick 20
and all intermediate pose checks. The scripted 72-refresh run still
travels 1034.111 vs 1034.093. The separate combat suite passed all
eight weapons, release, mid-flame replay and the wave cases. Peak
stock/balance/final-count populations were 10/4/2. check_waves.py
verified 111 WADs, 19 spawners and 8 balance targets.

## Lift and lockup coverage

The user's local analysis and English localization helped identify
candidate sections. Compared RAT templates and code. Object 249 is
falling geometry, not a cabin. Type 139 pairs rooms, including 19 and
20 in L03S02. Its update at 0x7f758 uses the linked room at template
offset 42. The first probe faced the panel from X=420 and used Cross.
It did not activate. At X=363 using R2, states 2 and 4 led to the paired
room and cleared the interaction lock. check_lifts.py positions the
player, then exercises the regular switches from both floors, repeats
use during travel, returns, and checks movement. It also reloads a
private state from 2340 and repeats the remaining trip.

The interpreted test first succeeded from boot. The private executable
rejected its own accelerated state at refresh 750 because the menu still
uses the interpreter. Moved the load to 2000 after level entry in the
same engine. Retained the engine compatibility guard. Both engines
then reached the first floor at 2494 and returned at 2935, including
the mid-trip restore. The controls reached 2496 and 2936 or 2937.
Final X was 487.40 vs 485.88. Both guest binaries checked all changed
instruction words, ammo, a full object pool, beacon, breathing and
the SPU interrupt needed for speech-gated doors. A two-stop fixture
does not cover every destination, interrupted script or softlock.

## Extra fixtures and limitations

A direct comparison of animation changes in the live rows shows why
first damage alone is insufficient. In L07S09 the warrior leaves the
approach loop at 2717 in stock, 2654 previously, 2714 now. It selects
different poses (352, 115, 137 respectively). In L07S08 slot 29 begins
the transition to sequence 598 at 2683 stock and 2667 now. Live combat
still has different choices and attack start times. check_motion.py
now flags a first-loss gap over 20 refreshes in either L07 pursuit
case. The contact tolerance in the frozen melee check is unchanged.

For the weapon sweep, run check_viewmodel.py with the local cue.
The initial default headless renderer did not execute PGXP. The hardware
Vulkan run confirmed that L07S08 has meshes for slots 0 through 3 only.
Populating inventory for the other four there cannot verify their
geometry. Checked the loaded model indices at 0x9910b + 24*(40+slot)
against the section templates. Slot 5 in L08S01 was still locked during
the fixture. L06S07 selects it when its inventory changes, so an extra
L1 selected the pistol instead. The regression uses L11S02, L06S07,
L02S03 and L09S02 for slots 4 to 7. A first bound of 0.006 on each
coefficient of the cancelling matrices left one to three outliers
in the pitch sweep. Use 0.010 and still verify the composed animation
scale, the translation envelope and the final bone matrix. This bound
is on a transform with magnitude 8. No temporal smoothing was added.

The eight private recompiled test slots yielded 78, 82, 77, 77, 74,
78, 72 and 79 distinct guest translations over 90 consecutive idle
turns each. The corresponding render count was one per slot. The
short R1 pulse produced 29, 34, 36, 12, 1, 36, 10 and 55 distinct
translations in the following window. The short pulse did not discharge
the laser in this fixture according to the initial interpretation.
Correction after the [ammo study](2026-12-26-ammo.md) — slot 4 is the
electric gun and the laser is slot 6. The L07S08 inventory test lacks
the laser model. Use L02S03 and check_ammo.py for laser consumption.
The check measures first-person root translations, not the motion of
every bone or changing lighting. Both engines passed the nine live
routes and 14 controlled cases. No attempt was made to force identical
random choices, replace animations or change the store of game assets.

## Windows package and cleanup

Verified the Windows x64 interpreter package 0.1.0-dev (8104236dc247).
The executable SHA-256 is
`EBAD171C779A4BF693FCB9CBF86F555218940269C9A6E60EDFDA74F848BC599A`.
The 11 accompanying files match the earlier fc1bd5b distribution.
The package loaded the old F9 copy and completed through refresh 33300.
All ten PNGs matched readyRC byte for byte, as did the 431 weapon pose
records. Game, AV and arms rows (433 each) and 866 actor rows matched
the old control over the same interval. The local turn again yielded
81 distinct guest roots and one rendered root. Repeating the eight
90-refresh Vulkan tests on the packaged interpreter gave the same
counts as the recompiled run. The vanilla boot, import, checksum,
save protection, level, state and opt-in checks passed with
`python -B tools/check_vanilla.py EXE CUE build-steady/van`.
`python -B tools/compare_timing.py --check` rechecks the existing
reference data only.

The two engines agreed byte for byte on the [nine routes](2026-12-26-stability-routes.csv)
and the existing [controlled motion results](2026-12-26-motion.csv).
Stock and Legacy refer to game rates within each engine. L07S08 still
applies a different number of damage ticks at a different per-tick value.
The nine routes are successful regression runs with known differences.

Before cleanup the isolated build-steady directory contained 1,026
files (1,303,435,145 bytes). This includes test states, traces, generated
code, PNGs, intermediate builds and disposable probe outputs. Keep the
separate packaged executable and this report. The PC runs used scripted
input in the game and isolated saves. No OS keys were held. No Steam Deck
was used.

Verified the report and both numeric tables outside build-steady before
removal. The path contained no tracked files, running test binaries or
reparse points. Confirmed its removal and rechecked the packaged EXE
hash. Free bytes on C/D/E were 23,577,923,584 / 206,632,910,848 /
45,934,166,016. Other workloads shared the machine.
