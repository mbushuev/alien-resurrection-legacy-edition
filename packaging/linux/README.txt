Alien Resurrection: Legacy Edition
Original vision. Modern hardware.

Vanilla Restoration is a development build. This unofficial independent
fan project is based on AlienReRecomp by Diego de Dios and contributors.
The original PlayStation game was developed by Argonaut Games.
There is no official affiliation or endorsement.

Use your own legally obtained Alien Resurrection disc image.
Keep the CUE and its BIN files together. No game code or assets are
included. Initial validation targets the USA release SLUS-00633.

Requirements
------------
- 64-bit Linux with glibc 2.35 or newer (Ubuntu 22.04, Debian 12, Fedora 36,
  SteamOS 3 and later), X11 or Wayland
- A Vulkan graphics driver: Mesa (mesa-vulkan-drivers on Debian/Ubuntu,
  vulkan-radeon / vulkan-intel on Arch, mesa-vulkan-drivers on Fedora) or
  the NVIDIA driver

Getting started
---------------
1. Keep the package contents together.
2. Open ./AlienResurrectionLE.
3. Choose Select disc image if needed, then Start game.

F2 opens the host settings. F11 toggles fullscreen. Use a controller
or WASD and arrows, Space to accept and Backspace to cancel.
Mouse look, quick saves and gameplay enhancements are optional.
The original contains flashing lights. Settings offers a limiter
for some level lights. Movies and demos are unaffected.

For desktop integration edit Exec and Icon in AlienResurrectionLE.desktop.

Files
-----
~/.local/share/AlienResurrectionLE/ or $XDG_DATA_HOME/AlienResurrectionLE/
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
