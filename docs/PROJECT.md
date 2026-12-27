# Alien Resurrection: Legacy Edition

## Official project identity

The official name of this project is:

Alien Resurrection: Legacy Edition

This name has been finalized and must be used consistently
throughout the entire project from the beginning.

Project identity:

- Full name: Alien Resurrection: Legacy Edition
- Short name: Alien Resurrection LE
- Abbreviation: ARLE
- Repository name: alien-resurrection-legacy-edition
- Windows executable: AlienResurrectionLE.exe
- Linux executable: AlienResurrectionLE
- macOS application: Alien Resurrection Legacy Edition.app
- Internal project identifier: AlienResurrectionLE
- Build artifact prefix: AlienResurrectionLE
- Slogan: Original vision. Modern hardware.

## Project direction

Legacy Edition is the primary target. It will combine accepted graphics, timing,
controls, interface and gameplay fixes while retaining the identity and atmosphere
of Argonaut Games' original release. Each module must pass its own tests before
it joins the default experience.

Vanilla is a permanent preservation option and the default regression profile.
It starts with original timing, 4:3, 1× and no gameplay enhancements.
A fresh interactive launcher offers Legacy Edition and Vanilla side by side.
Existing configurations retain their choices. Unattended comparisons keep
Vanilla as their baseline unless a preset is supplied explicitly.

Extras groups experimental upstream modifiers behind an explicit switch. They
are outside Legacy Edition's balance and stability targets. Switching to either
preset disables them.

## Upstream attribution

This project is an independent fork of:

https://github.com/DiegoDeDios/AlienReRecomp

Preserve the complete upstream license, copyright notices,
attribution, and relevant contributor credits.

Clearly acknowledge the technical contributions of the upstream
project and its developers.

Do not present upstream work as our own.

Clearly distinguish:

- Original game development by Argonaut Games.
- Original rights holders.
- Upstream recompilation and runtime development.
- Legacy Edition restoration and modernization work.

Include an appropriate statement explaining that this is an
unofficial, independently developed fan project with no official
affiliation or endorsement.

## Project initialization and branding

Apply the official Legacy Edition identity consistently to all
relevant project components from the beginning.

This includes:

- Local repository directory where appropriate.
- CMake project name.
- Build targets.
- Executable names.
- Application metadata.
- Window titles.
- Launcher title.
- Settings overlay title.
- About dialog.
- Version information.
- Windows executable metadata.
- Linux application metadata.
- macOS application metadata.
- Build scripts.
- Packaging scripts.
- CI/CD workflows.
- Release artifact names.
- Configuration directories.
- Application data directories.
- Log files.
- Diagnostic reports.
- Documentation.
- README.
- Screenshots and promotional material created in the future.

Audit all occurrences of the upstream project identity.

Do not perform an indiscriminate global search-and-replace.

Preserve original names where required for attribution,
compatibility, upstream references, licenses, technical identifiers,
and interaction with original game data.

Do not modify original PlayStation executable identifiers,
disc identifiers, memory card identifiers, or original resource
names simply for branding purposes.

Do not create or publish a remote GitHub repository unless
explicitly requested.

## Application data isolation

Legacy Edition must use its own application data directories.

It must not accidentally overwrite or modify the upstream
AlienReRecomp installation, configuration, save states,
memory cards, caches, or logs.

Use platform-appropriate application data locations.

Provide safe optional import of compatible memory card data
where practical.

Never automatically overwrite existing user progress.

Do not silently import upstream gameplay modifications or
performance settings.

## Visual identity

The visual identity should respect the original Alien Resurrection
game and its dark, industrial, science-fiction atmosphere.

Preserve the original game's visual identity and presentation.

Do not redesign the original game interface during the vanilla
restoration stage.

Preserve original:

- Intro sequences.
- Cinematics.
- Title screen artwork.
- Main menu artwork.
- Fonts.
- HUD.
- Inventory.
- Loading screens.
- In-game text.
- Credits.
- Sound effects.
- Music.
- Environmental presentation.

Use the Legacy Edition branding primarily in the host-side
application, launcher, settings interface, executable metadata,
and documentation.

Do not permanently modify original game assets to introduce
Legacy Edition branding.

Do not add unnecessary introductory splash screens.

Do not introduce modern visual elements into the original
in-game interface.

Disable upstream replacement artwork by default when the
original artwork is available and working correctly.

A dedicated Legacy Edition visual identity can be developed
during a later project stage.

## Versioning

Establish independent project versioning using semantic versioning.

Initial development version:

v0.1.0-dev

Initial development milestone:

Vanilla Restoration

Suggested development branch:

vanilla-restoration

Future verified baseline tag:

vanilla-baseline

Do not inherit upstream release version numbers as Legacy Edition
release numbers.

Record the exact upstream commit used as the foundation of the
fork.

Maintain a CHANGELOG.md documenting Legacy Edition changes
separately from upstream development history.

Include the current development version and Git commit identifier
in diagnostic output and application version information.

Do not mark the project as stable or production-ready until
the corresponding validation requirements have been met.

## Initial README identity

Use the following introduction as the foundation of the README:

# Alien Resurrection: Legacy Edition

*Original vision. Modern hardware.*

Alien Resurrection: Legacy Edition is an unofficial, open-source
preservation project dedicated to bringing Argonaut Games'
original 2000 PlayStation survival horror experience to modern
platforms while preserving its gameplay, atmosphere, and identity.

Built upon the technical foundation of AlienReRecomp, Legacy
Edition focuses on authentic gameplay behavior, accurate timing,
stability, and long-term preservation.

A legally obtained original copy of Alien Resurrection is required.
No original game assets are distributed with this project.

## Current development milestone

Stages 1 and 2 cover feature isolation and a graphics preview. The [renderer
log](research/2026-12-26-renderer.md) tracks hardware coverage, remaining
differences from DuckStation and reproduction commands. Keep the shader sources
in GLSL and regenerate all backends together. Do not copy DuckStation code.

Retain the five boundaries for future work.

- Classify world, first-person weapon, blended effects, UI and movie passes before batching.
- Preserve view-space XYZ with an explicit validity value from GTE projection through clipping.
- Identify decoded textures by page, CLUT, shared UV bounds and content hash.
- Route device bindings and the displayed button names through the same action table.
- Keep requested FOV, aspect, projection distances and observed transforms in CameraState.

Stage 3 is in progress. The [gameplay preview](LEGACY.md) targets the NTSC
refresh rate during live USA gameplay. Keep the original difficulty available
independently of timing and graphics. Verify hazards, combat and scripted
progression across later levels before considering either feature complete.
The global CPU speed modifier in Extras remains a separate experiment.

[Controls, HD text and lighting](LEGACY_FEATURES.md) are available for
testing in Legacy Edition. Further work includes rumble, menu integration,
material tuning and OpenXR.
