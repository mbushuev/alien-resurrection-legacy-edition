Alien Resurrection: Legacy Edition
Original vision. Modern hardware.

This is a development build. This unofficial independent
fan project is based on AlienReRecomp by Diego de Dios and contributors.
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
2. Open AlienResurrectionLE.exe.
3. Choose Select disc image if needed, then Start game.

F2 opens the host settings. F11 toggles fullscreen. Use a controller
or WASD and arrows, Space to accept and Backspace to cancel.
Settings opens with a play profile selector. Vanilla is the default.
Legacy preview enables 2x rendering, precision geometry, true colour,
bilinear texture filtering, Lanczos video and a 60 FPS target during
USA gameplay. The Legacy preset also enables modern controls, HUD,
text and lighting. Both presets keep original damage and inventory
rules unless you select optional balance changes. Settings > Gameplay
lets you turn off Legacy 60 FPS or try optional Legacy balance. Changes
to collected items and completed waves persist in saves.
F2 opens individual options in game. Restart for options marked "applies on next start".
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
%APPDATA%\AlienResurrectionLE\
Settings are in config.ini. Save at a station to write memcard0.mcr.
With the game closed, use --import-card PATH to copy a raw 128 KiB card
only if memcard0.mcr is absent. Use --save-dir DIR for a new profile.
Never point this option at another application's save directory.
Windows writes AlienResurrectionLE.log when launched without a console.

Licenses
--------
See LICENSE.txt for the MIT license, CREDITS.md for attribution and
licenses/ for SDL3 and Dear ImGui. All rights to the game and its
trademarks remain with their owners.
