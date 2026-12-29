Alien Resurrection: Reborn
Original vision. Modern hardware.

Development build of the independent fan port by @mbushuev.
https://github.com/mbushuev/alien-resurrection-reborn

Based on AlienReRecomp by Diego de Dios and contributors.
The original PlayStation game was developed by Argonaut Games.
There is no official affiliation or endorsement.

Use your own legally obtained Alien Resurrection disc image.
Keep the CUE and its BIN files together. Public builds contain no game
code or assets. Initial validation targets the USA release SLUS-00633.

Requirements
------------
- macOS 11 (Big Sur) or later, Apple Silicon or Intel

Getting started
---------------
1. Keep the package contents together.
2. Open Alien Resurrection Reborn.app.
3. On a fresh profile choose Reborn or Vanilla.
4. Choose Select disc image if needed, then Start game.

Use Play mode to switch later. Existing settings stay until you pick
a preset. Both presets keep the original damage and ammo settings.
- Reborn for PC. Widescreen 16:9, 2x resolution, mouse look,
  modern controls, dynamic lighting and a 60 FPS target in USA gameplay.
  HD text, HUD and wheels require the separate presentation pack.
- Vanilla for the original 4:3 presentation, controls and timing.

F2 opens the host menu. F11 toggles fullscreen.
Use F2 > Save game or Load game for Quicksave and nine manual slots.
Select a slot for its picture and date. Use Left or Right on Load game
to switch to the backup after an overwrite. F5 and F9 use only Quicksave
and are enabled in Reborn. Older snapshots have no picture
until saved again. Keep using memory card stations for long-term saves.

The original contains flashing lights. Settings offers a limiter
for some level lights. Movies and demos are unaffected.

The development app is ad-hoc signed and has not been notarized.

Files
-----
~/Library/Application Support/AlienResurrectionReborn/
Settings are in config.ini. Save at a station to write memcard0.mcr.
With the game closed, use --import-card PATH to copy a raw 128 KiB card
only if memcard0.mcr is absent. Use --save-dir DIR for a new profile.
Never point this option at another application's save directory.
Run from a terminal to see the log.

Licenses
--------
See LICENSE.txt for the MIT license, CREDITS.md for attribution and
licenses/ for SDL3 and Dear ImGui. All rights to the game and its
trademarks remain with their owners.
