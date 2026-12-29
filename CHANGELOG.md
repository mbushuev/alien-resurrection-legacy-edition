# Alien Resurrection: Reborn changelog

## Reborn development preview

- Move the active fork to [mbushuev/alien-resurrection-reborn](https://github.com/mbushuev/alien-resurrection-reborn). The default branch is `main`, development continues on `reborn-dev` and `upstream-baseline` preserves the original fork point.
- Credit @mbushuev as the author and maintainer of Reborn in the project documentation, packages and launcher.

## Development build, Stage 3

- Fix doubled laser energy use at 60 FPS. Apply hit checks on the same ticks as ammo and keep beam rendering smooth.
- Test consumption with each weapon model loaded and compare with DuckStation.
- Restore both scripted facehugger launches and adjust steering and running sound timing.
- Correct the warrior and soldier pursuit stride and a player snag while sliding along walls.
- Add a direct DuckStation comparison, checks for 50 lift panels and a three-mode depth replay.
- Stabilize first-person weapon placement during mouse turns with USA PGXP CPU tracking.
- Preserve fractional texture coordinates across GT4 subdivisions and correct world view rounding.
- Add World occlusion for opaque tracked geometry. Keep extended depth optional.
- Match the slower pursuit stride observed during live combat while retaining scripted runs.
- Add two-stop lift, mid-trip restore and weapon turn checks.

## v0.1.0-dev — Legacy performance

- Spread first-use texture uploads over multiple refreshes across USA Legacy gameplay. Prioritize visible foreground surfaces and skip draws outside the scissor.
- Protect active textures when a scene exceeds the cache limits. Add campaign section replay tests.
- Prevent repeated MMPX texture uploads during the first level explosion by indexing more small regions within the same 64 MiB payload limit.
- Skip redundant polling between scheduler events in USA Legacy 60 FPS gameplay.
- Refill the sound queue for three refreshes after a USA Legacy quick load.
- Measure window FPS and game speed against real time. Keep scripted FPS reports on the guest clock.
- Add host and texture counters for repeatable stall investigations.

## v0.1.0-dev — USA enemy movement

- Corrected pursuit speed and two scripted movement loops in Legacy 60 FPS.
- Matched the two-refresh leap integrator in free flight while keeping collision checks on every refresh.
- Adjusted facehugger contact damage in level 8 section 4 for Legacy balance only.
- Added private comparisons of joint poses, animation events, melee timing and jump trajectories.

## v0.1.0-dev — USA combat preview

- Timed continuous flames and fuel at a nominal 30 Hz during Legacy 60 FPS gameplay.
- Guarded empty reloads, finite ammo overflow and full object pools in Legacy gameplay.
- Reduced early rejection of close world geometry with Legacy 60 FPS and PGXP CPU enabled.
- Added private combat fixtures and a regression check for the speech interrupt used by doors.

## v0.1.0-dev — Gameplay timing preview

- Added a USA gameplay-only 60 FPS target to Legacy with corrections for hazards, animation rounding, object and AI timers. Kept stock timing for Vanilla and attract mode.
- Added an independent, opt-in balance experiment for the pistol, two pickups and eight spawn points. Both presets restore original balance.
- Added private USA recompilation, including identification of the BIOS interrupt return point, plus repeatable guest and movement tests. See [coverage and limitations](docs/LEGACY.md).

## v0.1.0-dev — Isolation and graphics preview

- Kept Vanilla as the reference and added the Legacy graphics preview. Moved upstream modifiers behind an Extras switch with a balance and stability warning.
- Gated native hooks on module and feature changes. Removed unwanted camera writes and inactive mouse and sprint paths.
- Added CPU precision tracking, projection diagnostics, culling, a vertex cache and optional world depth. Separated scene layers, tracked view positions and introduced camera snapshots.
- Added hardware MSAA, downsampling, colour options, separate display and movie filters, a decoded texture cache, MMPX, JINC2, mipmaps and anisotropy.
- Centralized action state, wheel binding and controller labels. Reserved Interact, Reload and Flashlight for future controls.
- Added [graphics verification](docs/research/2026-12-26-renderer.md) on the USA release. Other discs, full-game parity and Metal execution remain unverified.

## v0.1.0-dev — Vanilla Restoration

Initial development branch `vanilla-restoration`. Fork point [AlienReRecomp df8e5e0c924b8c63ce93e58d4176cd6a2218ea1c](https://github.com/DiegoDeDios/AlienReRecomp/commit/df8e5e0c924b8c63ce93e58d4176cd6a2218ea1c).

- Introduced the ARLE host identity, version and Git revision in the launcher, About dialog, logs and build metadata. Updated packaging and made CI build-only.
- Added a native Windows MinGW build path that handles spaces and reads a sibling ISO directory.
- Isolated user files, protected unreadable memory cards and added explicit raw card import with exclusive destination creation.
- Restored the game's default Invert Y and L3 binding. Used original pickup counts and a draining flashlight. Made the map, sprint, quick saves, direct inputs and flash limiter optional.
- Selected 4:3, 1×, disc artwork and a fixed 100% CPU budget. Kept the section-load cap and disabled accelerated leap and lighting adjustments at that setting.
- Restored timing for BIOS disc loads, drive commands, card scans, CPU stalls and GPU readiness. Added a comparison against DuckStation for the USA disc and reset the FPS readout after quick loads.
- Matched MDEC display cadence and sound bank waits more closely to the USA disc. Added `--trace-av` and [measurements for the film and first room](docs/research/2026-12-26-av.md).
- Added repeatable Windows smoke tests and a [validation plan](docs/VANILLA.md).

This is a development snapshot. The verified vanilla baseline remains open.
