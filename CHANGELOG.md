# Alien Resurrection: Legacy Edition changelog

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
