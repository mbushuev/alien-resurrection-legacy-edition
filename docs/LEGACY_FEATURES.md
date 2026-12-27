# Controls, interface and lighting preview

Choose **Legacy Edition** at first launch or under **Play mode** for
widescreen, mouse look, modern controls, HUD, text and lighting.
**Vanilla** keeps the original presentation. Existing profiles retain
their saved choices. Use **Settings → Legacy Edition** or F2 to adjust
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

For a personal Windows build, add `-LegacyAssets <folder>` to
`tools/build_windows.ps1`. The folder contains `localization` and
`ui_design`. Alternatively run
`python -B tools/install_legacy_assets.py <folder> <fresh-package>`.
The installer checks the full list of 24 local files before copying.
It includes the fonts' license notices. No presentation pack, disc,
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

The 2048² lamp shadow uses opaque and cutout geometry submitted to the
renderer. Alpha-blended particles, HUD sprites and the weapon do not
cast world shadows. The lamp is the only shadow-map source. Native point and line lights retain the game's vertex illumination.
The USA renderer reads the game's visibility masks for local highlights.
The shader uses a matte base, untinted reflections and reduced bump at
texture edges. It cannot
recover missing geometry or provide light transport through glass.

## Command line

- `--profile vanilla` selects original graphics and timing.
- `--profile legacy` preserves the old Stage 3 benchmark preset.
- `--profile modern` selects the current Legacy preview.
- `--loc ru --prompt-style pc` selects Russian HD text and keyboard prompts.
- `--no-modern-lighting` restores original lighting.
- `--no-flashlight-shadows` keeps the new beam but skips its shadow pass.
- `--force-flashlight` tests rendering at full brightness and bypasses the
  battery and switch for the beam. Leave it off during normal play.

See the [initial integration checks](research/2026-12-27-lighting.md)
and [native lighting measurements](research/2026-12-27-relight.md).
