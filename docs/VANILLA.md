# Vanilla Restoration

Alien Resurrection: Legacy Edition uses the USA PlayStation release as its first reference. The [research log](research/2026-12-26-windows.md) separates observations from the upstream port, local ARLE runs and the supplied DuckStation build.

## What changes on a clean profile

| Area | AlienReRecomp at the fork | ARLE v0.1.0-dev |
| --- | --- | --- |
| Rendering | Widescreen, 4×, PGXP, replacement artwork and filtered scaling | 4:3, 1×, original geometry, disc textures, sharp scaling |
| Timing | 300% adaptive, load cap bypass | 100% fixed, original VSync(3) during section loads |
| Controls | Faster direct sticks, direct mouse look, sprint on left click | Game stick path, left click sends L3, game's own Invert Y |
| Ammo pickups | 8 / 90 / 9 / 80 / 8 | Original routine for shotgun, pulse rifle, grenade, laser and rocket |
| Other changes | Sprint, infinite flashlight, map, quick save and flash limiting | Opt-in in Settings |
| Damage | Original at 100% | Original at 100% |

`aspect = 16:9` is the preferred ratio **when widescreen is enabled**. Likewise, sprint speed and stick curve fields are inactive until their corresponding switches are on. With unmodified timing, wrapped light and leap functions run the guest routines. Enabling the flash limiter is a separate choice. Headless runs default to the software renderer. Interactive play uses SDL GPU.

## Validation still needed

1. Compare equivalent boot, menu, level and demo events at matched inputs and align measurement windows. Distinguish vblank cadence from displayed frames. Check the original section-load transition, enemy leaps, lights and RNG on real gameplay.
2. Measure ammo gained from each pickup, flashlight runtime, enemy damage across difficulties, and stick latency. Check original audio and video sync, speech and all CD tracks by playing the local disc.
3. Finish every level. Exercise save, load and overwrite at real stations on disposable profiles, including imported saves. Check repeated boots and long sessions for stability.
4. Repeat on supported Windows renderers, Linux, Steam Deck and macOS. Verify the European release separately, especially 50 Hz timing. The inherited HLE BIOS, simplified CPU timing, CD model and European NTSC override remain limitations.

Reserve `vanilla-baseline` until this work is verified.

## Identity audit

The project, CMake executable target, Windows and Linux binaries, metadata, launcher and overlay, configuration root, logging, diagnostics, package scripts, media output, documentation and CI use the ARLE identity. `VERSION` is independent of upstream tags. GitHub Actions only builds interpreted packages. No publishing or tag deletion workflow is enabled.

Keep the following references intact.

- `SLUS_006.33`, `SLES_029.13`, `ALIEN.BIN`, the PS1 identifiers and memory card format belong to the game.
- `ALIEN_*`, `src/gen/alien`, the overrides list, `AlienResurrectionBinary` compatibility path and the save-state format are technical identifiers.
- Original licenses, upstream artwork notices and historical documentation retain attribution. `docs/media` contains inherited examples of upstream features. No game images or captures are installed by the packagers.
