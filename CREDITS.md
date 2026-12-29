# Alien Resurrection: Reborn — credits

## Original game and rights

Argonaut Games developed the original PlayStation game, published by Fox Interactive in 2000. All original game material, trademarks and associated rights remain with their respective owners. The original in-game credits are preserved.

## Recompilation and runtime

This project is an independent fork of [AlienReRecomp](https://github.com/DiegoDeDios/AlienReRecomp) by Diego de Dios and contributors. The exact starting revision is [df8e5e0c924b8c63ce93e58d4176cd6a2218ea1c](https://github.com/DiegoDeDios/AlienReRecomp/commit/df8e5e0c924b8c63ce93e58d4176cd6a2218ea1c). Its recompiler, MIPS interpreter, BIOS and hardware models, GPU renderer, launcher, settings overlay, gameplay extensions, reverse engineering and build tools form the technical foundation. The history also credits MajorSlaye and the JasonHababou pull requests for European disc support and view distance. Diego de Dios created the upstream replacement title logo. The inherited launcher artwork and optional in-game textures retain their original credits in the textures folder.

## Reborn

[@mbushuev](https://github.com/mbushuev) created and maintains Alien Resurrection: Reborn. The fork brings together the Vanilla preservation mode, modern rendering and audio, PC and Steam Deck controls, localization, save management and local installation tools.

## Headphone acoustics

The headphone filters derive from the [diffuse-field KEMAR measurements](https://sound.media.mit.edu/resources/KEMAR.html) by Bill Gardner and Keith Martin. Copyright 1994 MIT Media Laboratory. The processed coefficients and conversion notes are in `src/hw/kemar.inc` and `tools/prepare_hrtf.py`.

## Third-party contributions and references from AlienReRecomp

* [SDL3](https://libsdl.org) for windows, input, audio and the GPU API.
* [Dear ImGui](https://github.com/ocornut/imgui) for the launcher and the
  in-game overlay.
* [psx_psyq_signatures](https://github.com/lab313ru/psx_psyq_signatures) for
  identifying Sony's library functions.
* [Architecture of Consoles](https://github.com/flipacholas/Architecture-of-consoles)
  by Rodrigo Copetti, for PlayStation hardware reference.
* PGXP, originally by iCatButler for PCSX-R, for the idea behind precision
  geometry.
* [Rusty Style Texture Pack 05](https://www.deviantart.com/llexandro/art/Rusty-Style-Texture-Pack-05-685785801)
  by llexandro, the source of the HD menu bands and the launcher's background
  (recoloured and relit).
  The MIT License does not cover this artwork.

## License

The port's own source code and documentation are released under the
[MIT License](LICENSE). That covers only what was written for this
project:

* `third_party/imgui` is Dear ImGui, under its own MIT license
  (`third_party/imgui/LICENSE.txt`); SDL3 is used under the zlib license.
* *Alien Resurrection* itself (its code, data, artwork, text, music and
  trademarks) is not covered and not included. The screenshots and
  animations in `docs/media` show the game and remain the property of its
  owners; they are here only to illustrate the port.
* The C code that `tools/regen.sh` recompiles from your disc (`src/gen/`)
  is derived from the game, is not covered by this license and is not part
  of the repository. Recompiled builds contain it and are for personal use;
  the release packages are interpreted builds, which contain no game code
  and read it from the player's own disc image.

This is an independent fan project, not affiliated with or endorsed by 20th
Century Studios, Fox Interactive or Argonaut Games. *Alien Resurrection* and
all related game content belong to their owners; no game data is included.
