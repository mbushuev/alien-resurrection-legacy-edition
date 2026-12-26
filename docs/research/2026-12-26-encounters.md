# Stage 3 · direct DuckStation comparisons and lift coverage

26 December 2026 on Windows x64, starting at 4e5f852 on vanilla-restoration,
previous executable 8104236. Initial free bytes C/D/E were 23,572,168,704 /
206,632,910,848 / 42,902,016,000. PC only. The disposable build-encounter
tree holds all local guest dumps, private recompilation, transient harnesses,
portable DuckStation and images. No installed settings, memory cards,
quicksaves or user inputs are used. Same SLUS-00633 cue, Track 1 and
toolchain as [stability](2026-12-26-stability.md). The system PATH lacked
CMake, Ninja and GCC. Used the installed VS CMake tools and w64devkit
with the local matching SDL 3.4.18 SDK. Initial compile dispatch failed
before startup while preparing the build paths. Both Release builds
subsequently compiled.

## External reference

Used the installed DuckStation 0.1-13381-gc9c53b00c x64 dev in a fresh
portable copy with a local scph5501, Vulkan 4x, PGXP CPU, culling and
texture correction, 4:3, fast boot, muted backend, no CPU overclock.
Used the game's level VBlank counter at A49C4 to compare actors and
player motion. ARLE's host refresh includes the load and is unsuitable
for cross-emulator comparisons. The command-line routes use menu
selection and two writes to the guest section fields A4612 and 96BBE
at New Game on both sides. No writes during combat. DuckStation was
sampled via its exported PS1 RAM, as defined in the upstream
[settings](https://raw.githubusercontent.com/stenzek/duckstation/master/src/core/settings.cpp)
and [bus](https://raw.githubusercontent.com/stenzek/duckstation/master/src/core/bus.cpp).
Read at the first observation of each new clock value. Host sampling
can see different points in an update or miss short steps. Treat small
differences as approximate. This does not measure rendered frame pacing
or audio-device latency.

A first isolated boot used Main instead of Hacks for ExportSharedMemory.
The corrected copy exposed the PID-scoped map. The initial accelerated
route captured L08S04, then failed to reload the menu due to the wrong
hotkey names. Using SaveGameState1 and LoadGameState1 worked. For the
reference replay, only boot was fast-forwarded. Returned to 100% in
the menu and reloaded a private menu state for each additional walk.
Applied forward stick at level ticks 765 (8.4), 707 (7.9), 704 (7.8)
and 696 (7.4), Cross 380 ticks earlier and R2 at +590 and +930.
An input may be seen a few ticks later in the game. Compare with
the same input timeline in check_motion.py. No steering or forced
hit choices. The first loss of HP and the start of an attack animation
are distinct observations.

## Opening sequence experiments

In DuckStation both the accelerated and normal wall-clock walks gave
Y peaks of 651 and 651, movement at level tick 1066 and first damage
at 1494. The original-rate ARLE control gave 633/441, 1146 and 1561.
8104236 gave 345 on first hatch, reused the first slot on the second
launch (441), moved at 944 and took damage at 1488. Two different
reference systems explain the apparent 73-tick deficit in the earlier
study. The two eggs can swap the surviving runner.

A temporary CPU budget change around states 6 and 9 yielded movement
at 945 and first loss at 1568. The initial diagnostic read the wrong
player byte (373 instead of 371) for the pre-attachment state. Removed
the experiment and added temporary player-state telemetry. Retaining
the single-tick guest impulse during the hatch yielded both 651 peaks
and motion at 1072, but the runner could stop at the edge of contact
with no hit through 3065. Tested reference strides 1/2/3 during the
forced opening and after control returns. The test-only build initially
missed stdlib.h. References 1/1, 1/3, 2/2, 2/3, 3/1, 3/2 gave first
losses at 1584, none through 1985, 1568, 1568, 1584, 1568 respectively.
These comparisons alone cannot justify changing normal pursuit for all AI.

## Why the live encounters diverged

[Combat observations](2026-12-26-encounters-combat.csv) use level ticks
and absolute Y in world units. The DuckStation rows use the first complete
normal-speed capture for each encounter. L7S4 needed a longer run. Empty
cells mean not applicable or not seen by the end of the observation.
For L7S8 the two pose columns refer to slots 28 and 29 respectively.
For L7S9 both refer to slot 7, the first attack and its next transition.
All comparisons here use original balance.

- The original impulse at 50730 is needed for both launches while the
  player is in the pre-attachment state (371 = 15, 369 = 0). Check the
  actor type, callback and animation, including the initial 0 to 60
  pair. Ordinary combat leaps still use the two-tick integrator.
- The limit at 6E43C scales with elapsed time and the turn helper 5B6D4
  iterates again. A two-tick steering limit on single updates recovered
  the first runner near X/Z 5417/3334. Slowing the timers at 6D11C,
  6D198, 6DAE4 and 6DB30 alone or in combination did not fix the
  approach. The running sound countdown at 5A530, called from 6E318,
  consumes two shared random draws per emission. Advance this caller
  every other refresh for single steps. Retain the full single-step
  pursuit for type 19 when the player has flag 20000000 hex. This
  leaves the game's attack choice at 6D9D4 intact.
- L8S4 now reaches 651/651 and movement at 1072, six ticks late. First
  damage is still six ticks early (1488, 491 HP). The third loss moved
  further from the reference, 1808 to 1888 versus 1683. L7S4 had no
  hit in the first short reference run through 1855. The longer walk
  showed first damage at 2491. Legacy moved from 2864 to 2512. The
  next loss at 2736 is still much later than 2534.
- L7S9 exposed a collision issue. The player reached X = 1948 plus
  55/4096 (original-rate port plus 31/4096). DuckStation reached
  1948 minus 18/4096. At the end of the wall the port stopped on
  both axes. Legacy now examines the player's clipped X/Z results
  at 60348 and 603E8. For a stopped component within 1/64 of an
  integer plane, moving into it with tangential motion above 1/4,
  move back to the free side by 1/4096. Checking intended direction
  avoids alternating between +1 and -1. This is a geometric heuristic.
  It cannot infer arbitrary sloped boundaries. At tick 1100 Z now
  reaches 3984.069 versus 3984.011, previously 4358.010.
- With sliding restored, a uniform three-tick pursuit reference could
  trigger the warrior attack one 60-tick cycle early. At 1050 the
  reference separation was about 310 with the strike threshold at 256.
  Spreading one signed warrior displacement over all step+1 pieces
  gave about 331. The decision returned to 1118 in the diagnostic
  trace. First strike 352 starts at 1122 versus 1121–1124, followed
  by 260 at 1170 versus 1172. Previous 137 at 1122 had coincidentally
  hit at the reference tick 1151. The corrected encounter hits at
  1147. Death moved from 1225 to 1320 versus 1311. Later attacks
  can change even across two real DuckStation runs (352 or 137).
- In L7S8, tested soldier reference steps 3 through 8. Four improved
  slot 28 from pose 3 at 1028 to pose 6 at 1036, matching the first
  reference. Slot 29 left its loop at 1084 versus 1087, previously
  1072. Five could lead to damage as early as 1063. Slot 29 still
  selects 3/598 before 541 instead of 6/13. First loss at 1126
  versus 1129 includes different batching, 12 per tick versus 36
  in three ticks. Death now occurs earlier (1364 versus 1468).
  A further DuckStation run showed slot 29 at 1096 and HP loss at
  1135. The separate movement, pose and damage measurements matter.
- A visual effect caller at 19078 can consume 192 random entries per
  update, 9600 in ticks 1030–1079, from the same table as AI decisions.
  Tried throttling consumption at 2x, 3x and 4x with several stride
  variants. One variant matched the first strike but delayed death
  to about 2360. Discarded the random-table changes, trial switches
  and internal decision tracing. No script selects an attack in play.

## Live lifts and control recovery

Scanned 111 USA WADs, with 28 panels of type 139 and 22 of type 138.
Use original-rate and Legacy runs of check_panels.py for every panel.
These are direct starts facing the switch, followed by two R2 presses
and movement. For eleven hazardous setups only, raise initial HP to
32767 to isolate the interaction. The extra_hp column identifies them.
A linked panel must start travel, clear transit and return controls
at the expected section and room. Seven negative links must leave
the player mobile without a trip. Check for more than ten X/Z samples
during the movement probe and positive final HP. This is a bounded
control recovery test. It does not check all story prerequisites or
the ability to reach every switch from the campaign start.

The initial sweep and seven follow-up placements exposed timing and
fixture issues. L03S04 could kill the player before the switch, now
start earlier. The lower L08S04 panel in room 12 disappeared within
two updates at both 60 and 89 units. Ride from 5 before testing the
return. The suite also covers the L08S03 three-stop cycle. The first
original-rate pass lost the player after the L07S09 transfer and
saw one X/Z position after the L11S09 trip from room 4. Repeated the
former with higher HP. In the latter a facehugger interrupts the exit.
A longer observation through the state change and movement in four
directions yielded 104 positions and 3605 HP. Kept the two successful
retests with the other 48 original-rate rows.

For the comparison on DuckStation itself use the L03S02 trip 19 to
20. Interaction requested at level tick 1019, input locked at 1021,
travel at 1032, control released in 20 at 1337. Legacy showed 1021,
1032 and 1334. Other endpoints were compared between port modes only.

## Visibility

[View measurements](2026-12-26-encounters-views.csv) cover seven close
panel angles (offset 50 to 90) and five views looking outward (110 to
140). Match the player XYZ and yaw at L03S02 ticks 569 + 70*i with
the private DuckStation walls route. The initial port script exceeded
the limit of 32 writes in its seventh placement. The final script
changes only X and yaw after the first placement. Vulkan 4x, PGXP CPU
and culling, nearest sampling, dither and 4:3 on the port. These are
controlled settings, different from the everyday 16:9 preset. Run at
1280x960 with World, depth off and extended depth. All three simulations
were identical. Extended and World matched at every tested view.
Disabling depth changed RGB by more than one in 1773 and 687 pixels
in views 9 and 11. The changes were narrow seams. No large surface
inversion appeared in this set. The test does not cover every material,
transparent pass, camera motion or widescreen edge. Kept the renderer
unchanged.

For the numeric comparison use the last 12 original DuckStation
screenshots in capture order. Compare RGB box averages at 320x240
over rows 16:195 and columns 12:308. raw_mae is mean absolute channel
error before alignment. Use OpenCV grayscale normalized template
correlation with margins 25 rows and 30 columns, refine translation
only with ECC (100 steps, epsilon 1e-5, filter 5). Report X/Y shift
and RGB correlation and error in that central region. Depth columns
compare full-resolution port frames with each other, without alignment.
Front-on views show residual offsets. At oblique angles the grille's
perspective and texture projection differ substantially. Correlation
as low as 0.342 in view 5 is not a pass criterion for layer order.

## Running the checks

Use a private working tree under an ignored build directory. Replace
the placeholders with local paths. For DuckStation on Windows use a
fresh directory with the matching executable, DLLs, qt.conf, QtPlugins,
resources, translations, empty portable.txt and your own bios/scph5501.bin.
Do not pass an installed profile. Each invocation needs a fresh portable
directory and fresh output. Only the test window receives messages.

```sh
python -B tools/validation/duck_encounters.py PORTABLE CUE OUT/duck 84 79 78 74 lift walls
python -B tools/validation/check_motion.py EXE GUEST CUE TRACK OUT/motion --jobs 3
python -B tools/validation/check_panels.py EXE CUE TRACK OUT/stock --stock --jobs 3
python -B tools/validation/check_panels.py EXE CUE TRACK OUT/legacy --jobs 3
python -B tools/validation/check_lifts.py EXE CUE OUT/lifts --jobs 2
python -B tools/validation/check_occlusion.py EXE CUE OUT/views
python -B tools/validation/check_combat.py EXE CUE OUT/combat --stock --jobs 2
```

The first verification copy started too slowly for a fixed four-second
window search. Wait up to 30 seconds for the correct PID and game
window. The new walk gave L8S4 first loss 1495, L7S9 1151, L7S8 1135
and L7S4 2477. The lift repeated exactly. These runs show sampling
and input variability. The scripts use an isolated quick state.
The original-rate controls are internal baselines, separate from
the DuckStation measurements.

Both game engines passed the guest instruction checks. Identical route
tables from both builds, including all nine live audio/cadence checks.
The [14 deterministic animation, hit and leap checks](2026-12-26-motion.csv)
matched the preceding study byte for byte. Added checks for both egg
peaks and release timing, corner clearance and the first warrior strike.
Compiled test_legacy.c as in the stage 3 study. Its first new synthetic
soldier distance (15120) did not divide exactly for step 7. Corrected
the fixture to 30240 and verified both slide directions and axes,
guards, sound and pursuit for steps 1 through 8. Normal balance stays
the default. No change to the original-rate or PAL simulation.

[All 50 endpoint checks](2026-12-26-encounters-panels.csv) passed in
both port modes. Trip start and arrival are refreshes relative to R2.
Arrival differed by at most four refreshes, at 0805-07. The minimum
distinct X/Z count in Legacy was 103. The extended L11S09 exit gave
205 positions and 3114 HP. The two-stop save/load checks, starting in
19 and 20, both arrived at host refreshes 2494 and 2935 in Legacy,
with and without reload. Stock reached 2496 then 2937 or 2936.
No persistent control lock was observed in these windows. The separate
18 weapon runs passed. Stock, balance and exhausted waves reached
10, 4 and 2 live bodies, with both final counters at zero.

To tabulate a fresh comparison after the commands above use

```sh
python -B tools/validation/compare_encounters.py OUT/duck OUT/motion OUT/results --screens PORTABLE/screenshots --views OUT/views
```

With a fresh folder, capture walls last. Omit both optional paths for
combat alone. Use --previous with a previous motion folder if available.
Image metrics require Pillow, NumPy and OpenCV. Compared the extracted
rows with the first study, then ran again on the second portable capture.
In that repeat L7S8 slot 28 itself changed from pose 6 at 1036 to 3
at 1040 on DuckStation. Slot 29 retained 6. L7S4 second damage shifted
to 2835. The second reference ends the combat log just before zero HP
and therefore has blanks for death. The same two depth seams remained.
Further work should trace the second soldier's crowd avoidance and
later contact periods with repeated starts. Check other tight corridors
in motion and test story progression from ordinary saves before
considering Stage 3 complete.

## Windows package and cleanup

Built 33c1b168027c with tools/build_windows.ps1 in Release mode and
retained the separate AlienResurrectionLE-0.1.0-dev-33c1b16-windows-x64
directory next to the repository. SHA-256 of AlienResurrectionLE.exe

```
9789EE64E99A6E21A69A956039F7787A2222A3E1871BEA62FA40D88D96548B0C
```

On the packaged interpreter, tools/check_vanilla.py passed boot,
slot protection, import, checksum, state and option checks. Film 6677
refreshes, 3248 interior swaps and zero single-refresh gaps. Menu and
sound bank gaps 10 and 65. All four original-rate runs exactly matched
the previous 8104236 actor and player traces, 4600 frames per run.
The package repeated the [nine routes](2026-12-26-encounters-routes.csv)
and 14 controlled cases byte for byte. The routes CSV uses host refreshes
for first_loss and the combat CSV uses level ticks.

A local offline ARLE-DuckStation-33c1b16.html outside Git retains four
unmodified pairs (views 4, 5, 9 and 11) and a comparison slider. Verified
the embedded PNGs, 1280x960 dimensions, JS syntax, view switches and
slider logic with Node. No game images or private RAM are distributed.
All test processes exited. The disposable build-encounter directory
contains 2049 files (1,626,249,263 bytes), including earlier script
iterations replaced by the validation tools, local RAM and private
builds. All inputs were directed at test instances. No Steam Deck work.
Free bytes C/D/E immediately before removal were 23,498,477,568 /
206,632,910,848 / 48,707,313,664. Other workloads share these drives.

Verified the notes and all four numeric tables outside build-encounter.
The directory was untracked, private to this experiment, free of links
and no longer in use. Removed it, confirmed absence, rechecked the EXE
hash and left the pre-existing Python cache and older packages in place.
Final free bytes C/D/E were 23,498,178,560 / 206,632,910,848 /
50,337,828,864.
