# Controls, interface and lighting preview

With the USA disc, Reborn 60 FPS also covers the title menu. During
attract sequences the game consumes one input packet per recorded update.
The hardware renderer uses PGXP geometry to draw intermediate camera views.
The FPS display lists the rendered rate and the game's own update rate
separately. Character poses and game events follow the recording. Movies
and Vanilla keep their existing timing.

Choose **Reborn** at first launch or under **Play mode** for
widescreen, mouse look, modern controls, HUD, text and lighting.
**Vanilla** keeps the original presentation. Existing profiles retain
their saved choices. Use **Settings → Reborn** or F2 to adjust
individual features. Both modes support [snapshot slots](../README.md#save-and-resume).
The original third-stage comparison is documented in [Stage 3](STAGE3.md).

## Playing

| Control | Action |
| --- | --- |
| E / R | Interact / reload |
| F | Toggle the flashlight after picking it up |
| Q | Hold for the weapon wheel. Release to equip |
| Mouse wheel | Cycle weapons |
| Tab | Hold for items. Release to select without consuming |
| G | Use the selected item |
| Left click or E | Confirm an item while its wheel is open |
| Shift | Sprint while stamina lasts |
| Enter / Escape | Confirm / back in menus |

Each weapon card and the selected weapon in the centre show **magazine / reserve**.
A red count warns of an empty magazine. A percentage shows charge and
`INF` denotes an unlimited supply. With the HD HUD enabled, use **F2 →
Reborn → Crosshair** to select a small aperture, a dot, a broken ring,
a fine cross with a white centre dot, the original PS1 sight or no sight.
The fine cross is the default for new HD profiles. Existing selections are
preserved. The game still aims and moves the reticle.

On the US disc, modern controls with CPU PGXP smooth the standing camera
over changes in floor slope. The player's collision position and the
weapon continue to follow the game.

The HUD reads the game's weapon, ammo, key cards, auto-doc and tracker data.
On the US disc, the amber infection bar shows the time **remaining** after
implantation. Treatment clears it. The blue oxygen bar appears when the
game enables it, including underwater. Both turn red at low reserves.

The motion tracker appears when the character has it. Its two scan bands
move from the middle towards the top and bottom in sync with the original
ping. The central dot marks the player. Contacts come directly from the
game and can appear anywhere in the rectangular display. The screen colour
follows the character. The item and weapon wheels temporarily cover it.

The flashlight has its own action outside the item wheel. Modern sprint
uses the configured speed if it is at least 140%, otherwise 185%.
The supplied test profile used 190%. Test the original controls with
modern controls disabled.

## Presentation files

RebornSetup includes 25 presentation files, including the slim tracker and
the font licenses. A fresh installation and an upgrade both install the HD
interface and all six languages. The launcher retains your existing mode.

For a separate Windows development build, add `-LegacyAssets <folder>` to
`tools/build_windows.ps1`. The folder contains `localization` and
`ui_design`. Alternatively run
`python -B tools/install_legacy_assets.py <folder> <fresh-package>`.
That script checks 24 required files and copies the slim tracker when available. No presentation pack, disc,
save, generated game code or executable is added to the source repository.

HD text uses English, Russian, German, French, Spanish or Italian
and PC, Xbox, PlayStation or Switch prompts. The wide replacement
screens require HD text and widescreen. A missing locale or font pack
leaves the game text and HUD in place and disables the radial menus.
The supplied pack is separate from the optional texture replacements.

## Lighting

Use hardware rendering with PGXP. Enable CPU tracking and world depth
for the tested path. The lamp follows the game's charge, battery and
fade, including after loading a save. Its mechanical switch has separate
on and off sounds. A rejected toggle stays silent. The control sound
is synthesized locally, with no external sample or music.

In the launcher or F2, **Modern lighting** has a **Dynamic shadows**
switch. Existing profiles default to on. With tracing off or Ray Tracing
selected, it uses a 2048-square flashlight map and up to four local
shadow cubes. Switch it off to keep the beam and room lighting without
the added dynamic shadows. Door connectivity and baked shading remain.

**Traced shadows** appears under **Tracing method**. It requires both
Dynamic shadows and Path Tracing. Disable it for Shadow Maps while
retaining traced indirect light and the selected reflections. The game
keeps your preference when a parent setting changes. Maps also cover
the interval while section geometry is loading. Traced visibility uses
the flashlight and room lights. Painted panels have a separate atlas.
Alpha-blended particles, HUD sprites and the weapon do not cast world shadows.

**High-contrast lighting** adds contact shading, diffuse fill and a wider
falloff for native lights. The flashlight beam scatters along the line of
sight. The renderer locates painted fixtures on their original triangles
and remembers nearby stationary shadow casters when they leave the view.
On US maps, closed doors exclude disconnected light sources. During
travel, both tracing modes use the current door panels. Shadow filtering
follows the receiving surface across slopes and separates faces at corners.
Original lighting baked into the level textures and vertices remains.

The launcher and F2 share these controls under High-contrast lighting.
The settings file stores them under `[legacy]` along with `dynamic_shadows`
and `path_shadows`.

- **Light source reflections** (`reflections`) controls reflected lights.
- **Environment reflections** (`traced_reflections`) controls reflected
  geometry. It requires either tracing method.
- **Color grading and contrast** (`color_grading`) controls the final
  tone curve, shadow tint, grain and vignette. Switching it off preserves
  the new lighting model and leaves the HUD alone.
- **Ray Tracing** (`ray_tracing`) traces textured
  triangles on the GPU for glossy reflections and diffuse light transfer.
  It uses a local cache of game geometry and requires PGXP and decoded
  textures. This hybrid renderer works without a dedicated RT API.
  Unseen areas, transparent surfaces and fine details can be missing.
  Light reflections and mapped shadows can both work with tracing off.
- **Path Tracing** (`path_tracing`, off by default) replaces the local
  ray pass while enabled. On the US disc, it reads the textured geometry
  of every room in the current MAP at load time. A reflection can show a
  wall behind the player before the camera has turned. It requires the
  hardware renderer, PGXP, texture cache, modern and high-contrast lighting.
  Turn both reflection switches off to keep diffuse bounce lighting alone.
  The setting in F2 is shared with the launcher.
  The primary view uses rasterization. Secondary rays can hit the MAP
  or a separate live mesh of enemies, sliding doors and solid objects
  outside the camera view. They use up to three hits, alternating samples
  and a 480×270 temporal reconstruction. Moving character reflections
  shorten the history on the affected surface. Flashlight toggles
  preserve accumulated room occlusion.
  The first reflection ray also samples semi-transparent map textures
  and active particle sprites up to the nearest solid hit. Blending,
  reflected texture detail and custom effects are approximate. Hatching
  eggs use the animation's vertex interpolation even behind the camera.
  Only active objects in the loaded section are available. The 4096
  live face slots go to nearby whole objects first, then translucent
  triangles (up to 1024) and sprites (up to 256).
  On an unsupported map the renderer falls back to local tracing.

**Blue lens flares** adds horizontal blue streaks near bright lights.
Toggle them in the launcher or F2 under Settings. They default to on
with modern lighting and work with either contrast setting. To turn
them off from a configuration file, set `lens_flares = false` under
`[legacy]`. Vanilla bypasses both effects.

## Command line

- `--profile vanilla` selects original graphics and timing.
- `--profile legacy` preserves the old Stage 3 benchmark preset.
- `--profile modern` selects the current Reborn preview.
- `--loc ru --prompt-style pc` selects Russian HD text and keyboard prompts.
- `--crosshair 0..5` selects PS1, aperture, dot, broken ring, fine cross (default, 4) or hidden.
- `--no-modern-lighting` restores original lighting.
- `--no-lens-flares` hides blue streaks. `--lens-flares` enables them.
- `--no-contrast-lighting` keeps modern shadows with the softer light preset.
- `--[no-]reflections` switches fixture and environment reflections.
- `--[no-]color-grading` switches the final colour treatment.
- `--[no-]ray-tracing` switches room rays and diffuse probes.
- `--[no-]path-tracing` switches section-wide transport. Enabling this
  takes priority over `ray_tracing` and preserves its saved value.
- `--[no-]dynamic-shadows` controls the added flashlight and room shadows.
- `--[no-]path-shadows` controls direct traced visibility within Path Tracing.
- `--no-flashlight-shadows` keeps the new beam but skips its shadow pass.
- `--force-flashlight` tests rendering at full brightness and bypasses the
  battery and switch for the beam. Leave it off during normal play.

See the [initial integration checks](research/2026-12-27-lighting.md)
and [native lighting measurements](research/2026-12-27-relight.md).
