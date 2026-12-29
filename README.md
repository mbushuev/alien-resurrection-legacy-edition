# Alien Resurrection: Reborn

*Original vision. Modern hardware.*

**Alien Resurrection: Reborn** is an independent fan port by [@mbushuev](https://github.com/mbushuev) of the PlayStation game developed by Argonaut Games in 2000. It builds on [AlienReRecomp](https://github.com/DiegoDeDios/AlienReRecomp) by Diego de Dios and contributors.

Choose **Reborn** for widescreen, modern controls, dynamic lighting, Path Tracing and spatial audio on PC and Steam Deck. Choose **Vanilla** for the original presentation and pacing. Both modes use your own disc image and leave it untouched.

**Development preview · v0.1.0-dev** · [Main](https://github.com/mbushuev/alien-resurrection-reborn/tree/main) · [Development](https://github.com/mbushuev/alien-resurrection-reborn/tree/reborn-dev) · [Original fork point](https://github.com/mbushuev/alien-resurrection-reborn/tree/upstream-baseline) · [Credits](CREDITS.md)

## In-game lighting showcase

Choose **Live Scene / AURIGA** in the launcher, or run `AlienResurrectionReborn --auriga --disc PATH --save-dir PROFILE` with a US disc image. [AURIGA](docs/AURIGA.md) uses four live campaign sections for directed camera shots, repeatable performance measurements and matching visual checkpoints. Try `--auriga-displays` for the pursuit and both walls of the hall, `--auriga-ambush` for the feeding room or `--auriga-dive` for the flooded bay and facehugger attack. Run `--auriga-study` for the separate mist and orbiting light experiment or `--auriga-stress` for a 21 second test with a pursuit and an explosion.

## Standalone technology demonstration

Follow the [Reborn Engine roadmap](docs/reborn-engine/ROADMAP.md) and [measured progress](docs/reborn-engine/PROGRESS.md) for the lighting, atmosphere and performance work.

[MERIDIAN](showcase/README.md) is an original two-minute Reborn Engine showcase with a free camera, synchronized comparison and full-resolution capture. It builds independently and runs without a game disc. A separate benchmark uses a fixed route.

## Start playing

You need your own legally obtained disc image. The public interpreter reads the game from that image. RebornSetup can also build a private executable from your own USA disc. See [Windows x64](docs/LOCAL_SETUP.md) or [Linux x86_64 and Steam Deck](docs/LINUX_SETUP.md) for installation, updates and rollback. Keep the installation directory and its backups private.

1. Keep the original `.cue` and all its `.bin` tracks together. Testing focuses on the USA disc (`SLUS-00633`). The European path (`SLES-02913`) currently uses NTSC timing.
2. Open `AlienResurrectionReborn.exe` on Windows, `./AlienResurrectionReborn` on Linux or `Alien Resurrection Reborn.app` on macOS. See [build instructions](docs/BUILDING.md). No external emulator or BIOS is required to play.
3. On a fresh profile, choose a mode. Choose **Select disc image** if the launcher did not find the CUE, then **Start game**. Windows also checks an `ISO` folder next to the unpacked package.

## Which mode should I choose?

| | Reborn · recommended for PC | Vanilla · original presentation |
| --- | --- | --- |
| Display | 16:9, 2× internal resolution, stabilized geometry, filtered textures | 4:3, 1×, original geometry and textures |
| Timing | Targets 60 FPS in USA gameplay. Original movie and menu timing | Original CPU budget and gameplay timing |
| Controls | Mouse look, separate use and reload, sprint | Original stick response and button scheme |
| Light and interface | Per-pixel light and flashlight shadows. Optional HD interface and radial menus | Original lighting, HUD and text |
| Sound | Enhanced stereo, optional 3D headphone rendering | Classic PS1 |
| Save options | F2 slots and F5/F9 shortcuts | F2 slots. Shortcuts off by default |

Choose **Play mode** in the launcher to switch. Existing profiles keep their settings. **Custom** means your selection differs from the presets. Choosing a preset replaces those options and keeps the disc, language, bindings and saves. Both presets turn off experimental **Extras** and the optional **Reborn balance** changes.

On first launch Reborn copies your previous `AlienResurrectionLE` profile into `AlienResurrectionReborn` if the new folder is absent. Settings, memory cards, screenshots, slots and backups are preserved. The old folder stays intact. An explicit `--save-dir` bypasses migration.

Use **Settings → Text language** in the launcher or F2 for English, Russian, German, French, Spanish or Italian. Both menus switch immediately, including in Vanilla. The Windows and Linux local-link installers include these languages for the launcher, F2 and the game.

RebornSetup includes [HD text, translated screens, HUD and wheels](docs/LEGACY_FEATURES.md). Builds without these assets keep the original text and HUD. [Modern lighting](docs/GRAPHICS.md) requires hardware rendering and PGXP. Reborn prefers Vulkan Ray Query for Path Tracing and falls back to shader traversal on GPUs without RT support. Choose **Path Tracing backend → Software** to force the portable path. Changing this backend, Graphics API or Skip intro movies requires a restart. Resolution, MSAA and texture sampling apply when you close F2. See [live graphics settings](docs/GRAPHICS.md) and [sound and optional local movies](docs/REBORN_MEDIA.md).

This preview has known [combat and timing differences](docs/STAGE3.md). The [60 FPS target and optional balance changes](docs/LEGACY.md) are separate settings. Full campaign and PAL parity are still under review. See the [roadmap](docs/PROJECT.md) and [validation plan](docs/VANILLA.md).

## Controls

| Action | Reborn | Vanilla |
| --- | --- | --- |
| Move and look | WASD and mouse | Sticks or WASD and arrows |
| Interact / reload | E / R | F for the original action |
| Flashlight / use selected item | F after pickup / G | Select an item and press E to use it |
| Choose weapon / item | Hold Q / Tab with the HD interface | Original inventory |
| Host menu / fullscreen | F2 or hold Select + Start / F11 | Same |

See [controls and interface](docs/LEGACY_FEATURES.md) for wheel behavior and **Controls** in the launcher for bindings. The original game contains flashing lights. **Settings → Extras → Enable experimental modifiers → Limit flashing lights** limits some level lights. Other effects, demos and movies are unaffected.

## Save and resume

Use **F2 → Save game** or **Load game**. The first entry is **Quicksave**. The nine manual slots are independent. In Reborn, **F5** replaces only Quicksave and **F9** loads it. In the menu, select a row to see the screenshot, level, section and local time. Confirm loads and overwrites. Use **Left / Right** or the backup button on the load screen to switch between the current entry and its previous version.

The original `quicksave.state` still works. Older saves show a placeholder until you save again. Keep each `.state` file with its `.preview` and any `.bak` files when copying a profile. Missing images do not block loading. If a save is damaged or incompatible, try its backup and save to an empty slot.

Snapshots wait for a safe point and depend on disc and runtime compatibility. **Save at a station** for lasting progress on the memory card, especially before changing builds.

## Progress and profiles

| Platform | Default Reborn directory |
| --- | --- |
| Windows | `%APPDATA%\AlienResurrectionReborn\` |
| Linux | `$XDG_DATA_HOME/AlienResurrectionReborn/` or `~/.local/share/AlienResurrectionReborn/` |
| macOS | `~/Library/Application Support/AlienResurrectionReborn/` |

Reborn keeps its own `config.ini`, raw cards, snapshot slots and texture overrides. It never searches upstream profiles. On Windows, launches without a console log to `AlienResurrectionReborn.log`. Run `--version` for the build ID.

Save normally at a station. For a one-time import, close the game and run the following from the Windows package directory, substituting your own raw 128 KiB card path.

```powershell
.\AlienResurrectionReborn.exe --import-card "D:\My saves\old.mcd"
```

This copies the whole card to `memcard0.mcr` only if that file is absent. Header and directory checks are performed before writing. No configuration or quick state is imported. An existing card, even a blank one, blocks import. To keep two profiles use `--save-dir "D:\My saves\Reborn second profile"` for the import and each subsequent launch. Choose a new folder dedicated to Reborn. Do not share a writable directory across applications or running instances. Importing a card can restore the original game's saved options.

## Project history and rights

Reborn began at [DiegoDeDios/AlienReRecomp, df8e5e0](https://github.com/DiegoDeDios/AlienReRecomp/commit/df8e5e0c924b8c63ce93e58d4176cd6a2218ea1c). Diego de Dios and the upstream contributors developed the recompiler, interpreter, hardware runtime, renderer and launcher. [Credits](CREDITS.md) list their work, the game's authors and additional licenses. [Changes](CHANGELOG.md) track Reborn separately. The [project brief](docs/PROJECT.md) records the identity and preservation requirements. The [MIT license](LICENSE) covers the port's own source and documentation. Game content, trademarks and third-party artwork retain their respective rights.

This is an independent fan project with no affiliation with or endorsement from Argonaut Games, Fox Interactive, 20th Century Studios or the original rights holders.
