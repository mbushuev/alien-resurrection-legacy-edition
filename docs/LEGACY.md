# USA gameplay preview

See [controls, interface and lighting](LEGACY_FEATURES.md) for the current Reborn preview.
See the [Stage 3 checkpoint](STAGE3.md) for assumptions, remaining defects and reproduction steps.

Choose **Play mode → Reborn** for 16:9, 2× rendering and a gameplay
target of one update per NTSC refresh (about 59.83 Hz on SLUS-00633).
The first interactive launch offers both modes. Existing custom profiles
keep their frame-rate choice. Either preset restores original balance settings.

Under **Gameplay** you can change **Reborn 60 FPS** and **Reborn balance**
independently. These changes apply on the next gameplay update. To compare
graphics without changing the gameplay rate, use `--profile legacy --original-rate`.
For the original graphics with the timing experiment, use `--profile vanilla --legacy-60`.
The European release stays on its existing path.

## Timing

The extra CPU budget starts at the gameplay frame wait with a live player.
The original clock remains in the film, menu and recorded attract sequence.
Automatic timing and the global CPU speed option in Extras are mutually
exclusive. On the command line the last rate option wins.

Updates that already use elapsed refreshes retain that clock. Selected counters
that advanced with every call now use a nominal 30 Hz reference. This includes
periodic acid and facehugger contact checks, two AI checks, a slow animation rounding case,
oscillating and pulsing objects, barrier phase, object and spawn cooldowns,
continuous water or gas contact, flamethrower emission and fuel use, and
laser energy and hit checks. The beam still draws every refresh.
Individual breath changes still run
immediately. The original game could slow below 30 FPS, so a fixed reference
does not reproduce every slowdown. The target depends on scene and host load.

Scripted routes keep their 30 Hz reference. Most pursuit uses a nominal
20 Hz stride. Soldiers use three ticks in the closing run and four in
other actions. Warriors spread a single move across the collision checks
during the close run. Their target and range timers count three-refresh
intervals. Facehuggers keep
the original egg launch impulse and use separate steering, footstep and
post-implantation timing. For a facehugger emerging from an egg,
the open animation can trigger the launch between two normal polls.
The survivor starts with a single-refresh jump after implantation.
After a close hit on a vertical ascent, apply two-refresh physics while
the player's damage feedback is active. The 60 Hz contact check limits
hits on ascent to the close-attack radius.
This is an approximation of the observed hit windows.
Reborn keeps the extra poses between reference updates and checks movement
against the level on every refresh. Leap displacement and momentum are
calculated separately. A wall or low ceiling can still shift the landing.

Quick saves now include the adaptive gameplay CPU budget and the work
already spent on the current refresh. Older quick saves still load.

## Gameplay fixes

Reborn 60 FPS corrects a small player collision error at corners. While
sliding, a stopped axis can end up just inside a wall and catch on the
next edge. Move that component to the free side of the plane when the
error is within 1/64 unit and the player is still moving along the wall.

With either USA gameplay option enabled, a reload with an empty magazine
and no reserve leaves both at zero. Finite ammo pickups stop at 32767 to
keep the signed count positive. Negative reserves still mean infinite ammo.
When all 96 object slots are occupied, an enemy spawner waits for space
without spending a spawn. Switch off both options for the stock routines.

With Reborn 60 FPS and PGXP CPU enabled, selected world polygons close to
the camera reach the renderer for clipping. This preserves the depth order.
It cannot recover geometry behind the camera or repair level collision.

World occlusion tests verified transparent world geometry against solid
surfaces. Near-coplanar details have a small depth bias. Blended pixels
leave depth unchanged. Overlapping translucent layers still depend on
draw order. Extended depth also tests less reliable projections.

## Optional balance

Use `--legacy-balance` to try the following adjustments on the USA disc.
`--original-balance` disables them. The changes do not require Extras.

| Situation | Original | Experiment |
| --- | --- | --- |
| Pistol base damage | 255 | 256 |
| Shotgun and pulse rifle pickups in levels 6–9 | 4 and 60 | 6 and 70 |
| Level 7 section 4, two waves | 15 each | 8 each |
| Level 7 section 8, two marine waves | 65535 each, active limit 10, delay field 0 | 6 each, limit 4, delay field 4 |
| Level 7 section 9, two waves | 20 each | 8 each |
| Level 8 section 4, two waves | 10 each | 6 each |
| Level 8 section 4, facehugger contact with the player | 409 base, 491 on Normal | 342 base, 410 on Normal |

Extra ammo overrides the pickup adjustment. Starting inventory, infinite ammo,
other spawn points and the level 5 chase retain their usual rules. The game
keeps collected ammo and completed waves in saves. For a clean comparison
start from a save before the encounter and keep the same settings throughout.
The wave caps are experimental. Late-game progression and encounter difficulty
still need playtesting.

## Validation

Use private working directories with a local USA disc. From the repository
root, with SDL3 available, run the following for either build. Substitute
the relevant executable paths. The optional target verifies the instruction
sites on Track 1, exercises inventory, spawns and breathing with synthetic
objects, and checks the speech interrupt used by some doors.

```sh
cmake --build build-local/rc --target legacy_guest_test -j 8
build-local/rc/legacy_guest_test "../ISO/Alien Resurrection (USA) (Track 1).bin"
python -B tools/validation/check_gameplay.py build-local/rc/AlienResurrectionReborn "../ISO/Alien Resurrection (USA).cue" build-local/room
python -B tools/validation/check_combat.py build-local/rc/AlienResurrectionReborn "../ISO/Alien Resurrection (USA).cue" build-local/combat --stock
```

The second check uses Vulkan. It writes local screenshots, logs and a numeric
summary. Pass `--duck PATH/duckstation.log` from `capture_duck.py --gpu` for
the CD timing comparison. The first-room route has no usable firearm. It
measures movement, section loading and audio generation. It cannot certify
weapon handling, projectile damage, all collisions or later story triggers.
See the [room measurements](research/2026-12-26-stage3.md).

The combat check starts directly in level 7 section 8 and supplies weapons
and scripted inputs in test RAM. It checks all eight weapon slots, release,
reload, replay after state load and the two marine spawners. Use a new
directory. Keep its temporary save state, logs and RAM dumps private.
The optional `--stock` adds original-rate weapon controls. The `arms` rows
in `--trace-game` contain frame, weapon, magazine, reserve, two action bytes,
buttons, interaction, active enemies, section status, inventory bits and
player type. See the [combat measurements](research/2026-12-26-combat.md).

The inventory test above can use fallback actions when a section lacks
a weapon model. Measure actual consumption with the section-specific
[ammo checks](research/2026-12-26-ammo.md). Use a new directory.
Pass `--laser-only` for holds, short presses and a mid-reload restore.
Add `--beam` for a 2x Vulkan capture with Pillow.

```sh
python -B tools/validation/check_ammo.py build-local/rc/AlienResurrectionReborn "../ISO/Alien Resurrection (USA).cue" build-local/ammo --jobs 3
```

For enemy motion, use an executable and guest test from the same build.
Run from the repository root with a local USA disc and a new output directory.

```sh
python -B tools/validation/check_motion.py build-local/rc/AlienResurrectionReborn build-local/rc/legacy_guest_test "../ISO/Alien Resurrection (USA).cue" "../ISO/Alien Resurrection (USA) (Track 1).bin" build-local/motion
```

This runs nine walks and replays local snapshots for the pose, melee and
leap checks. For each pair of different reference poses the extra update
must differ from both endpoints. Held poses must remain still.
Three controlled warrior jumps start from stationary copies of
live actors. Use only your own fresh snapshots. Keep the RAM files and
raw logs private. `--trace-actors` includes `--trace-game` and adds per-slot
character type, HP, position, velocity, push, animation rate, animation
pointer, frame pair, blend phase, sequence index, pause and yaw.
See the [enemy movement study](research/2026-12-26-motion.md) and
[follow-up measurements](research/2026-12-26-stability.md).
The [DuckStation comparison](research/2026-12-26-encounters.md)
includes live attacks, all 50 lift endpoints and 12 close-up views.
The [next comparison](research/2026-12-26-stagecheck.md) measures the
two hatches, the opening soldier attack, the remaining differences
and restores during lift travel. The [frame time study](research/2026-12-26-frame-time.md)
includes a paced Vulkan test, the idle pistol, overlapping wall markings
and a further comparison of live attacks. The [attack selection study](research/2026-12-26-duel.md)
tracks the next strike in 7.8 and 7.9 and measures a private build in a
real Vulkan window. Use `--window` in `check_frame_time.py` for this path.
Use `--trace-choices` on a separate run to observe the interpreter's
animation requests and random table reads. This forces interpreted execution.
Run the synthetic depth test and all
USA lift panels with the following commands.

```sh
build-local/rc/legacy_guest_test --depth
python -B tools/validation/check_panels.py build-local/rc/AlienResurrectionReborn "../ISO/Alien Resurrection (USA).cue" "../ISO/Alien Resurrection (USA) (Track 1).bin" build-local/panels --restore
```

For the two-stop lift and the first-person mouse turn tests, use a fresh
directory for each. The lift test checks both starting floors, repeated
activation, a mid-trip restore, return travel and player movement. The
weapon test uses Vulkan and tracks the idle root and transformed vertices in all eight slots.

```sh
python -B tools/validation/check_lifts.py build-local/rc/AlienResurrectionReborn "../ISO/Alien Resurrection (USA).cue" build-local/lifts --jobs 2
python -B tools/validation/check_viewmodel.py build-local/rc/AlienResurrectionReborn "../ISO/Alien Resurrection (USA).cue" build-local/weapons
```

## Performance testing

The FPS readout in a window counts game buffer flips per real second.
Speed is the guest refresh rate as a percentage of the nominal NTSC
rate. A 30 FPS menu at 100% speed is playing in real time. Headless
`--show-fps` still reports flips per emulated second for timing tests.

Use `--trace-perf --trace-game --trace-actors --trace-av` with headless
Vulkan to compare unpaced costs on the same machine and inputs. The
`perf` fields are refresh, host work and presentation time in
microseconds, cumulative flips, VRAM render passes, queued draws,
texture uploads, evictions, resident KiB, USA flash intensity and CPU
cycle scale, followed by deferred texture requests. A request counts
per primitive, so several can refer to one region. The resident
estimate excludes driver overhead. Host work
includes emulation and command recording. Presentation includes submission
and any fence waits. Neither column is a hardware GPU timestamp.
Headless presentation excludes the window scaler and VSync.

For two matching logs and a half-open refresh interval use

```sh
python -B tools/validation/compare_perf.py before/run.log after/run.log 19450 19700
```

This checks player, actor, inventory and audio traces before printing
host costs. Avoid screenshots inside the measured interval because
a readback waits on the GPU. Use a separate comparison for screenshots.
See [first level stutter](research/2026-12-26-stalls.md).
