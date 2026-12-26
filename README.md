# Alien Resurrection: Legacy Edition

*Original vision. Modern hardware.*

Alien Resurrection: Legacy Edition is an unofficial, open-source preservation project dedicated to bringing Argonaut Games' original 2000 PlayStation survival horror experience to modern platforms while preserving its gameplay, atmosphere, and identity.

Built upon the technical foundation of [AlienReRecomp](https://github.com/DiegoDeDios/AlienReRecomp), Legacy Edition focuses on authentic gameplay behavior, accurate timing, stability, and long-term preservation.

A legally obtained original copy of Alien Resurrection is required.
No original game assets are distributed with this project.

## Independent preservation fork

[Alien Resurrection: Legacy Edition](https://github.com/mbushuev/alien-resurrection-legacy-edition) is a separately maintained version of [Diego de Dios' AlienReRecomp](https://github.com/DiegoDeDios/AlienReRecomp). Our goal is to preserve the original PlayStation experience, including its pacing, difficulty, artwork and sound. Changes to gameplay and presentation are opt-in. The original disc stays untouched.

Development takes place on [`vanilla-restoration`](https://github.com/mbushuev/alien-resurrection-legacy-edition/tree/vanilla-restoration). The [`main` branch](https://github.com/mbushuev/alien-resurrection-legacy-edition/tree/main) preserves the unmodified upstream starting point. See [Credits](CREDITS.md) for the original developers and upstream contributions.

## Current development milestone

**Vanilla Restoration · v0.1.0-dev**

The immediate objective is to establish a verified, faithful implementation of the original PlayStation game before introducing any additional gameplay or rendering modernization.

Alien Resurrection LE (ARLE) is in development. Initial testing covers the USA disc, the opening movies, menu, attract mode and the beginning of level one. Timing and gameplay parity remain under investigation. See the [Windows research log](docs/research/2026-12-26-windows.md), [post-intro timing comparison](docs/research/2026-12-26-timing.md), [audio sync and first-room measurements](docs/research/2026-12-26-av.md) and [validation plan](docs/VANILLA.md).

## Start playing

1. Keep the original `.cue` and all its `.bin` tracks together. The USA release is `SLUS-00633`. The inherited European path (`SLES-02913`) uses NTSC timing and has not been validated for PAL accuracy.
2. Open `AlienResurrectionLE.exe` on Windows, `./AlienResurrectionLE` on Linux or `Alien Resurrection Legacy Edition.app` on macOS. [Build instructions](docs/BUILDING.md) cover each platform.
3. Choose **Select disc image** and open the CUE if it was not detected. A folder named `ISO` beside the unpacked Windows package is detected automatically. Choose **Start game**.

The packaged interpreter reads code and content from your disc. DuckStation and an external BIOS are only needed for independent reference tests.

## Original behavior and optional settings

First launch uses the original intro, 4:3 presentation, 1× internal resolution, integer geometry, disc artwork, a fixed 100% CPU budget and the game's own stick handling. The game's Invert Y setting and saved options take precedence. No sprint, extra ammunition, unlimited battery, map, quick saves, direct mouse look or damage adjustments are applied by default.

The original game contains flashing lights. **Settings → Limit flashing lights** enables the upstream limiter for some level lights. Other effects, demos and movies are unaffected.

| Action | Default input |
| --- | --- |
| Move and look | Left and right sticks, or WASD and arrows |
| Navigate, accept, go back | D-pad or arrows, Space, Backspace |
| Fire, action, use item | Left Ctrl, F, E |
| Original pause | Start or Esc |
| Host settings | F2 or hold Select + Start |
| Fullscreen | F11 |

Use **Controls** to opt into direct mouse look or responsive sticks. **Reset to defaults** on Settings and **Reset controls** on Controls reset their respective pages. Gameplay and rendering enhancements inherited from AlienReRecomp are optional. Higher CPU settings also enable its high-frame-rate adjustments.

## Progress and profiles

| Platform | Default ARLE directory |
| --- | --- |
| Windows | `%APPDATA%\AlienResurrectionLE\` |
| Linux | `$XDG_DATA_HOME/AlienResurrectionLE/` or `~/.local/share/AlienResurrectionLE/` |
| macOS | `~/Library/Application Support/AlienResurrectionLE/` |

ARLE keeps its own `config.ini`, raw cards, optional `quicksave.state` and texture overrides. It never searches upstream profiles. On Windows, launches without a console log to `AlienResurrectionLE.log`. Run `--version` for the build ID.

Save normally at a station. For a one-time import, close the game and run the following from the Windows package directory, substituting your own raw 128 KiB card path.

```powershell
.\AlienResurrectionLE.exe --import-card "D:\My saves\old.mcd"
```

This copies the whole card to `memcard0.mcr` only if that file is absent. Header and directory checks are performed before writing. No configuration or quick state is imported. An existing card, even a blank one, blocks import. To keep two profiles use `--save-dir "D:\My saves\ARLE second profile"` for the import and each subsequent launch. Choose a new folder dedicated to ARLE. Do not share a writable directory across applications or running instances. Importing a card can restore the original game's saved options.

## Project history and rights

The local fork starts at [DiegoDeDios/AlienReRecomp, df8e5e0](https://github.com/DiegoDeDios/AlienReRecomp/commit/df8e5e0c924b8c63ce93e58d4176cd6a2218ea1c). Diego de Dios and the upstream contributors developed the recompiler, interpreter, hardware runtime, renderer and launcher. [Credits](CREDITS.md) list their work, the game's authors and additional licenses. [Changes](CHANGELOG.md) track Legacy Edition separately. The [project brief](docs/PROJECT.md) records the identity and preservation requirements. The [MIT license](LICENSE) covers the port's own source and documentation. Game content, trademarks and third-party artwork retain their respective rights.

This is an independent fan project with no affiliation with or endorsement from Argonaut Games, Fox Interactive, 20th Century Studios or the original rights holders.
