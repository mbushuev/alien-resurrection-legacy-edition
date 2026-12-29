Alien Resurrection: Reborn
Original vision. Modern hardware.

Development build of the independent fan port by @mbushuev.
https://github.com/mbushuev/alien-resurrection-reborn

Based on AlienReRecomp by Diego de Dios and contributors.
The original PlayStation game was developed by Argonaut Games.
There is no official affiliation or endorsement.

Use your own legally obtained Alien Resurrection disc image.
Keep the CUE and its BIN files together. No game code or assets are
included. Initial validation targets the USA release SLUS-00633.

Requirements
------------
- Windows 10 or 11, 64-bit
- A graphics card with Vulkan or Direct3D 12 support

Getting started
---------------
1. Keep the package contents together.
2. Open AlienResurrectionReborn.exe.
3. On a fresh profile choose Reborn or Vanilla.
4. Choose Select disc image if needed, then Start game.

Use Play mode to switch later. Existing settings stay until you pick
a preset. Both presets keep the original damage and ammo settings.
- Reborn for PC. Widescreen 16:9, 2x resolution, mouse look,
  modern controls, dynamic lighting and a 60 FPS target in USA gameplay.
  HD text, HUD and wheels require the separate presentation pack.
- Vanilla for the original 4:3 presentation, controls and timing.

On first launch Reborn imports AlienResurrectionLE to a new profile if
needed. The old profile stays available. Settings > Text language selects
English, Russian, German, French, Spanish or Italian. Settings > Audio
offers Classic PS1, Enhanced and 3D Binaural (headphones). Vanilla uses PS1.
Optional personal clips go in movies/<id>.mp4 or movies/<id>.mkv next to
the EXE. The local decoder is tools/ffmpeg.exe or REBORN_FFMPEG.
Without a working replacement the original disc plays.

F2 opens the host menu. F11 toggles fullscreen.
Use F2 > Save game or Load game for Quicksave and nine manual slots.
Select a slot for its picture and date. Use Left or Right on Load game
to switch to the backup after an overwrite. F5 and F9 use only Quicksave
and are enabled in Reborn. Older snapshots have no picture
until saved again. Keep using memory card stations for long-term saves.

Extras contains upstream experiments that may affect balance and
stability. The original contains flashing lights. The optional Extras
limiter affects some level lights. Movies and demos are unaffected.

In modern controls, use E to interact, R to reload and F to toggle
the flashlight once collected. Hold Q for weapons or Tab for items.
Releasing Tab selects an item. Use G to apply it. The HD HUD, wheels
and translated text use optional localization and ui_design folders.
Modern lighting requires the hardware renderer and PGXP.

Keep SDL3.dll next to the executable. If needed, try another graphics API.

Files
-----
%APPDATA%\AlienResurrectionReborn\
Settings are in config.ini. Save at a station to write memcard0.mcr.
With the game closed, use --import-card PATH to copy a raw 128 KiB card
only if memcard0.mcr is absent. Use --save-dir DIR for a new profile.
Never point this option at another application's save directory.
Windows writes AlienResurrectionReborn.log when launched without a console.

Licenses
--------
See LICENSE.txt for the MIT license, CREDITS.md for attribution and
licenses/ for SDL3 and Dear ImGui. All rights to the game and its
trademarks remain with their owners.
