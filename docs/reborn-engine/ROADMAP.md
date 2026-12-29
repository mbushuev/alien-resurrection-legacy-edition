# Reborn Engine — Advanced Lighting, Atmosphere and Technology Demo

## Project

Alien Resurrection: Reborn

Repository:
https://github.com/mbushuev/alien-resurrection-reborn

This task continues development of our existing project.

Work with the CURRENT implementation in the local repository.
Inspect the current branch, working tree, development history,
technical documentation, existing renderer, shaders, benchmarks,
and recent changes before making implementation decisions.

The repository may contain newer functionality than described
in this prompt.

Treat this document as a set of engineering objectives and
acceptance criteria. Adapt implementation details to the actual
architecture discovered in the repository.

Do not unnecessarily replace working systems.

This is a substantial, multi-stage engineering task.

Perform actual research, implementation, compilation, testing,
profiling, visual verification, optimization and documentation.

Do not stop after producing a proposal or architecture document.

---

# 1. Primary objectives

Implement the following five major graphical capabilities:

1. Volumetric Lighting
2. Volumetric Fog
3. Native HDR output optimized for OLED displays
4. Contact Shadows
5. Particle Lighting

Additionally, develop a standalone, fully interactive graphics
technology demonstration and benchmarking environment:

Reborn Engine — Technology Demo

The demonstration must use the actual production renderer and
production implementations of the new graphical features.

It must be independent of original game assets and executable
without an Alien Resurrection disc image.

The new graphical systems must be designed for reuse in future
game integrations.

The long-term objective is to evolve the existing renderer into
a reusable graphics modernization framework:

Reborn Engine

Alien Resurrection: Reborn remains the first production game
integration and the primary compatibility target.

Do not compromise the existing game implementation in pursuit
of architectural generalization.

---

# 2. Important existing capabilities

The current project already contains a substantial custom
rendering implementation.

Investigate the actual implementation of:

- Custom hybrid Path Tracing.
- Software ray traversal.
- Vulkan Ray Query hardware acceleration.
- Existing acceleration structures.
- Static and dynamic geometry tracking.
- Existing light transport.
- Diffuse indirect lighting.
- Reflections.
- Dynamic shadows.
- Flashlight rendering.
- Existing emissive materials.
- Existing particle and electrical spark lighting.
- Existing light extraction.
- Original PlayStation vertex lighting preservation.
- Dynamic actor tracking.
- Geometry reconstruction.
- PGXP and perspective correction.
- Depth reconstruction.
- Texture reconstruction and filtering.
- Existing temporal accumulation.
- Existing frame history management.
- Existing image stabilization.
- Existing Steam Deck optimizations.
- Current Vulkan, Direct3D and Metal integration.

Specific investigation starting points include:

src/render/
src/render/gpu_hw.c
src/render/shaders/
src/render/shaders/path_trace.frag
src/render/shaders/direct_rt.frag
src/render/shaders/room_ray.glsl
src/render/shaders/rq_hit.glsl
src/render/shaders/rq_scene.glsl

Also inspect all newer renderer modules, generated shader files,
shader compilation tools, configuration systems, launcher code,
and relevant research documents.

Some of these paths may have changed.

Do not assume a capability is missing until the current
implementation has been inspected.

Extend working implementations where appropriate.

Do not create a parallel replacement Path Tracing renderer.

Do not introduce a dependency on NVIDIA RTX Remix or any
vendor-specific external remastering framework.

Preserve the project's existing ability to run on integrated
graphics and GPUs without dedicated ray tracing hardware.

---

# 3. Non-negotiable performance requirements

The existing Steam Deck performance is one of the most important
achievements of this project.

Preserving that performance is a primary requirement.

## Primary hardware targets

### Steam Deck OLED

- SteamOS.
- Native Linux executable.
- Vulkan.
- 1280x800 display.
- Existing production graphics configuration.
- Existing hardware and software ray traversal paths.
- Approximately 60 FPS gameplay.
- Stable frame pacing.
- Reasonable battery consumption.
- No mandatory external frame generation.

### Development laptop

ASUS ROG Zephyrus G14 (2025)

- NVIDIA GeForce RTX 5070 Ti Laptop GPU.
- 2880x1800 OLED.
- 120 Hz.
- Windows 11.

### Secondary targets

- Integrated AMD graphics.
- Integrated Intel graphics.
- Desktop GPUs without hardware ray tracing.
- Existing supported Direct3D and Metal configurations.

## Existing Steam Deck baseline

Previous project measurements reportedly demonstrated
approximately 59.83 FPS in tested scenes using configurations
including:

- 3x internal resolution.
- 2x MSAA.
- 16x anisotropic filtering.
- MMPX4.
- Path Tracing.
- Reflections.
- Traced shadows.
- Vulkan Ray Query.

Verify the current baseline independently.

Inspect relevant existing research documents, including
the Steam Deck performance reports from December 2026.

Do not assume that previous results automatically apply to the
current branch or every game location.

The effective original NTSC gameplay target may be approximately
59.828 Hz rather than exactly 60.000 Hz.

Preserve the existing correct gameplay clock.

Do not modify simulation timing to achieve a prettier FPS counter.

## Performance acceptance rules

The new production Steam Deck preset should preserve the existing
reference gameplay rate with all five new capabilities available
and enabled at meaningful, visually effective quality levels,
when HDR output is supported.

Stable real gameplay performance is more important than maximum
quality settings.

However:

- Do not silently disable Path Tracing.
- Do not silently disable reflections.
- Do not silently disable existing shadows.
- Do not silently reduce existing rendering resolution.
- Do not silently remove MSAA.
- Do not silently reduce existing texture quality.
- Do not use frame generation to claim native performance.
- Do not modify the game clock.
- Do not skip gameplay updates.
- Do not reduce enemy activity.
- Do not simplify original game simulation.
- Do not introduce visible instability to meet a benchmark.

Any proposed compromise to existing visual quality must be
explicitly measured, documented and exposed as an optional setting.

If the current implementation does not have enough GPU or CPU
headroom, investigate and optimize existing rendering work.

Find redundant calculations, unnecessary synchronization,
duplicate visibility tests, bandwidth costs, expensive memory
access patterns, unnecessary resource transitions, excessive
render passes and redundant CPU/GPU work.

Do not assume that adding new effects necessarily requires adding
an equivalent amount of entirely new rendering work.

Reuse existing intermediate results whenever possible.

---

# 4. Phase A — Baseline audit and performance capture

Before implementing new effects, establish a reproducible baseline.

Record:

- Exact Git commit SHA.
- Active branch.
- Local modifications.
- Compiler version.
- Build configuration.
- Shader compilation configuration.
- Graphics backend.
- Operating system.
- GPU and driver.
- Display mode and refresh rate.
- Internal rendering resolution.
- Current graphics settings.
- Current Path Tracing backend.
- Current CPU and GPU workload.

Measure the existing game using available repeatable test routes.

Include:

- Empty corridor.
- Complex indoor environment.
- Multiple dynamic lights.
- Flashlight enabled.
- Flashlight disabled.
- Active enemy.
- Multiple enemies.
- Combat.
- Weapon effects.
- Reflections.
- Background section loading.
- Rapid camera movement.
- Previously identified expensive Steam Deck scenes.
- Existing level 7.8 and other available benchmark fixtures.

Collect:

- Average FPS.
- Actual presentation intervals.
- Game simulation rate.
- CPU frame time.
- GPU frame time.
- Main thread time.
- Worker thread time.
- GPU pass timings.
- P50, P90, P95, P99 and P99.9 frame times.
- Worst frame times.
- Consecutive missed presentation deadlines.
- GPU memory use.
- CPU memory use.
- Texture cache behavior.
- Shader compilation stalls.
- Power consumption when measurable.
- Energy per frame when measurable.
- Audio underruns.
- Input responsiveness.

Separately measure uncapped workload capacity where the existing
runtime allows this without modifying simulation speed.

Differentiate GPU execution time from waiting for presentation.

Do not use the game's internal FPS counter as the sole performance
indicator.

Keep screenshots and intrusive instrumentation outside primary
performance measurement runs.

Preserve existing benchmark routes, configurations and results
for before-and-after comparisons.

Create:

docs/reborn-engine/BASELINE.md

---

# 5. Phase B — Reusable renderer architecture

The new implementation must be designed for reuse in other games.

Future target environments may include:

- Other PlayStation games.
- Different game engines.
- Native PC games.
- Different world coordinate systems.
- Different camera projection models.
- Different material representations.
- Different lighting models.
- Different scene extraction methods.

Do not implement the new graphical systems directly around
Alien Resurrection-specific RAM addresses, object IDs, level IDs
or internal game structures.

Introduce or extend a clear separation between:

1. Game-specific scene extraction.
2. Generic scene representation.
3. Rendering algorithms.
4. Platform and graphics API integration.
5. Presentation and output processing.

A possible conceptual architecture is:

Game Adapter
    -> Scene Description
    -> Geometry and Material Providers
    -> Unified Light System
    -> Particle Providers
    -> Participating Media
    -> Reborn Renderer
    -> HDR/SDR Output

The exact implementation should follow the existing codebase
where practical.

Avoid large speculative rewrites.

## Generic scene representation

Provide reusable interfaces for:

- Camera transforms.
- Current and previous view-projection matrices.
- World-space positions.
- Coordinate-system conversion.
- World scale.
- Depth and depth validity.
- Surface normals.
- Motion information.
- Static geometry.
- Dynamic geometry.
- Materials.
- Emissive surfaces.
- Dynamic light sources.
- Particle emitters.
- Fog volumes.
- Environment parameters.
- Existing acceleration structures.
- Optional scene metadata.

Make coordinate conventions explicit.

Do not assume that one unit in every future game represents
the same physical distance.

Centralize all necessary game-specific conversions in adapters.

## Game-specific isolation

Alien Resurrection-specific code may:

- Identify existing light sources.
- Extract camera and object data.
- Identify original particles.
- Identify original gameplay events.
- Provide environmental parameters.
- Identify special rooms or surfaces.

Generic renderer code must operate on renderer-owned descriptions.

The standalone demo must use the same generic interfaces.

The demo must never depend on emulated PlayStation RAM,
game-specific function hooks, or Alien Resurrection object types.

## Architectural restrictions

Do not force a separate repository at this stage.

Do not require the entire existing renderer to be rewritten
as a standalone engine.

Extract reusable boundaries incrementally and preserve existing
functionality throughout the process.

Avoid unnecessary abstractions, excessive memory allocations,
virtual dispatch in hot loops and avoidable geometry duplication.

---

# 6. Phase C — Unified Light System

Implement or extend a reusable light representation shared by
all relevant rendering systems.

Support at minimum:

- Point lights.
- Spotlights.
- Directional lights where appropriate.
- Flashlights.
- Emissive surface lights.
- Short-lived transient lights.
- Particle-generated lights.
- Line or capsule approximations where useful.
- Optional area light descriptions.

Each light should support appropriate parameters such as:

- Stable identifier.
- Position.
- Previous position.
- Direction.
- Color.
- Intensity.
- Range.
- Falloff.
- Inner and outer cone.
- Source radius.
- Shadow behavior.
- Volumetric contribution.
- Reflection contribution.
- Lifetime.
- Dynamic priority.
- Temporal stability information.

Avoid forcing every light to use every expensive feature.

Light selection and importance must be based on meaningful
criteria such as:

- Projected screen influence.
- Intensity.
- Distance.
- Visibility.
- Contribution to important surfaces.
- Contribution to volumetric scattering.
- Temporal stability.
- Relation to the player camera.

Investigate efficient tiled, clustered or other suitable light
assignment strategies.

Use stable selection with hysteresis or equivalent techniques
to prevent visible light popping.

Reuse existing Path Tracing and shadow information.

Prevent double counting between original baked vertex lighting,
existing dynamic lights, emissive materials, particle lights
and newly introduced illumination.

The unified system should make it possible for a single weapon
flash to affect:

- Nearby surfaces.
- Existing reflections.
- Volumetric scattering.
- Nearby smoke.
- Particle appearance.
- Contact shadows where appropriate.
- HDR highlights.

---

# 7. Phase D — Linear HDR rendering and OLED output

Implement a genuine high-dynamic-range rendering and presentation
pipeline.

Do not implement HDR as a simple brightness or saturation filter
applied to the existing final SDR image.

## 7.1 Existing color pipeline audit

Inspect:

- Original PS1 color decoding.
- Vertex colors.
- Texture sampling.
- Existing lighting calculations.
- Intermediate render target formats.
- Path Tracing accumulation.
- Reflection accumulation.
- Existing exposure and tone mapping.
- Gamma conversions.
- Blending.
- UI composition.
- Screenshot output.
- Video playback.
- Final presentation.

Identify all locations where information above the SDR range
is currently clipped, quantized or unintentionally compressed.

Investigate conversions that may already be compensating for
PS1-era color behavior.

Preserve original artistic intent.

## 7.2 Linear lighting

Use a suitable linear-light working representation for HDR-aware
lighting, blending, scattering and composition.

Prefer FP16 intermediate resources where their precision and
range are beneficial.

Use other formats where validated to preserve quality while
reducing memory bandwidth and GPU cost.

Do not convert every intermediate texture to FP16 unnecessarily.

Maintain consistent color-space definitions.

Avoid:

- Incorrect double gamma conversion.
- Applying tone mapping multiple times.
- Incorrect sRGB sampling.
- Negative radiance instability.
- NaN and infinity propagation.
- Excessive clipping.
- Uncontrolled saturation shifts.
- Raised black levels.

Where the existing renderer uses approximate nonlinear operations,
investigate their visual purpose before changing them.

Preserve the current SDR appearance as closely as practical
when HDR is disabled.

## 7.3 HDR output support

Investigate and implement appropriate output paths for:

- HDR10 / PQ.
- scRGB where supported.
- Native HDR on supported SteamOS configurations.
- Windows HDR.
- SDR fallback.
- Additional supported platforms when practical.

Use the current capabilities of the existing rendering framework,
operating system and graphics backend.

Verify swapchain formats, color spaces and metadata support
against the actual active runtime.

Do not report HDR as active merely because a floating-point
render target exists.

Confirm that the final presentation path is genuinely HDR-capable.

Handle:

- HDR unavailable.
- HDR disabled in the operating system.
- Switching between displays.
- Windowed and fullscreen modes.
- Display changes.
- Swapchain recreation.
- Device loss.
- Steam Deck Gaming Mode.
- Desktop Mode.
- External displays.

Provide a visible diagnostic describing the actual output mode
and relevant limitations.

## 7.4 OLED presentation philosophy

The current game presentation has deliberately been tuned for
OLED displays.

The game is intended to remain dark, atmospheric and threatening.

Do not globally brighten the game.

Preserve:

- Deep blacks.
- Dark corridors.
- Low-light visibility.
- Near-black detail.
- Original color relationships.
- Original environmental mood.
- Important gameplay visibility.

Allow highlights to benefit from the additional range:

- Electrical sparks.
- Weapon flashes.
- Emergency lights.
- Laser beams.
- Flames.
- Explosions.
- Illuminated displays.
- Bright reflections.
- Flashlight hotspots.
- Volumetric light scattering.

Avoid aggressive global auto-exposure.

Automatic exposure should be disabled by default unless an
existing requirement provides a strong reason otherwise.

Do not introduce artificial visibility assistance.

## 7.5 User settings

Provide appropriate controls for:

- Output mode: Auto / SDR / supported HDR modes.
- Peak display luminance.
- Paper white.
- HUD luminance.
- Highlight roll-off.
- Near-black calibration.
- Optional exposure adjustment.
- HDR calibration screen.
- Restore defaults.

Use physically meaningful units where possible.

Do not change operating-system HDR or display settings without
explicit user permission.

## 7.6 HDR validation

Provide controlled calibration patterns for:

- Absolute black.
- Near-black steps.
- Neutral gray.
- Paper white.
- Highlight gradients.
- Peak brightness clipping.
- Saturated highlights.
- Dark color gradients.
- UI brightness.

Add diagnostics for:

- Output color space.
- Active transfer function.
- Render target formats.
- Exposure.
- Minimum and maximum luminance.
- Luminance histogram.
- Clipped pixel count.
- Invalid color values.

Support linear HDR captures or another appropriate lossless
high-precision diagnostic format.

Provide SDR previews of HDR captures for ordinary comparison.

Never use an ordinary SDR screenshot as the only evidence
of correct HDR presentation.

---

# 8. Phase E — Contact Shadows

First analyze the current shadows and Path Tracing implementation.

Determine which contact shadows are already correctly represented
and which are missing, unstable or insufficiently detailed.

Implement additional contact shadows only where they improve
the current result.

## Primary goals

Improve grounding and local depth perception around:

- Enemy feet.
- Alien limbs.
- Enemies crawling on walls.
- Enemies crawling on ceilings.
- Dynamic objects.
- Corpses.
- Pickups.
- Crates.
- Doors.
- Mechanical structures.
- Small geometry intersections.

Investigate the following techniques:

- Short-distance world-space ray queries.
- Existing software BVH traversal.
- Reuse of existing direct shadow rays.
- Screen-space contact shadows.
- Hybrid approaches.
- Depth-aware temporal stabilization.
- Selective processing of relevant pixels.

Select the implementation that provides the best measurable
quality and performance balance.

## Required behavior

Contact shadows must:

- Respect light direction where applicable.
- Follow moving geometry.
- Remain stable during camera movement.
- Avoid excessive darkening.
- Avoid visible halos.
- Avoid self-shadowing artifacts.
- Avoid shadow detachment.
- Avoid strong edge artifacts.
- Avoid incorrect screen-space intersections.
- Avoid darkening transparent particles and UI.
- Handle incomplete or invalid reconstructed geometry safely.
- Preserve existing original baked shading.

Do not multiply an additional dark shadow onto a surface that
has already received equivalent direct-light occlusion.

Avoid treating generic ambient occlusion as a complete substitute
for contact shadows.

Provide controls for:

- Enable/disable.
- Quality.
- Strength.
- Maximum distance.
- Debug visualization.

World-space scale must be configurable by the game adapter.

Ensure the algorithm works with both supported ray traversal
backends where practical.

---

# 9. Phase F — Particle Lighting

Implement an extensible lighting system for original and
renderer-generated particles.

Do not change original gameplay events, damage, collision,
particle lifetime or random number progression.

Investigate existing original particle representations and
current upstream or Reborn particle lighting.

Build on already implemented electrical spark and transient
light support.

## 9.1 Emissive particles

Support visually appropriate illumination from:

- Electrical sparks.
- Weapon muzzle flashes.
- Projectile effects.
- Laser beams.
- Explosions.
- Flames.
- Burning surfaces.
- Electrical arcs.
- Other verified emissive effects.

Support:

- Color evolution.
- Intensity evolution.
- Lifetime-based attenuation.
- Position interpolation where appropriate.
- Short-lived point lights.
- Aggregated particle illumination.
- Line and capsule light approximations.
- Volumetric contribution.
- Optional shadow contribution.
- Reflection contribution.

Avoid adding unrelated light sources to the original game.

The game adapter should explicitly classify relevant effects
where automatic recognition is unreliable.

## 9.2 Lit particles

Allow existing or new visual particles to receive lighting from:

- Flashlights.
- Environmental lights.
- Emergency lights.
- Weapon flashes.
- Explosions.
- Nearby emissive geometry.

Relevant particle types include:

- Smoke.
- Steam.
- Dust.
- Debris.
- Suspended particles.
- Other non-emissive effects.

Support soft intersection with scene depth where practical.

Preserve original visual identity and transparency behavior.

Avoid converting all original sprites into modern replacement
effects during this task.

## 9.3 Particle light aggregation

Steam Deck performance must remain a priority.

Do not create an expensive fully shadowed light for every spark.

Investigate:

- Spatial clustering.
- Intensity-weighted aggregation.
- Temporal grouping.
- Screen-space tile assignment.
- Per-cluster light budgets.
- Stable importance selection.
- Approximate emission volumes.
- Reuse of particle bounds.
- GPU-friendly compact buffers.

A burst of hundreds of sparks should be representable by a small
number of meaningful lighting sources where visually appropriate.

Avoid obvious transitions between individual and aggregated
lighting.

Ensure short-lived lights do not cause uncontrolled temporal
ghosting or persistent highlights after disappearing.

---

# 10. Phase G — Shared volumetric atmosphere system

Volumetric Lighting and Volumetric Fog must share the same
participating-media infrastructure where appropriate.

Do not implement two unrelated expensive post-processing effects.

Investigate a camera-frustum-aligned froxel grid as the primary
candidate, while allowing another approach if measurements
demonstrate a better solution.

The architecture should support:

- Configurable XY resolution.
- Configurable depth slices.
- Nonlinear depth distribution.
- Near-camera precision.
- Spatially varying density.
- Absorption.
- In-scattering.
- Extinction.
- Light visibility.
- Anisotropic scattering.
- Emission.
- Temporal accumulation.
- Depth-aware reconstruction.
- Local volumes.
- Global environment parameters.

Use physically motivated approximations where they provide
stable, efficient and artistically controllable results.

Avoid unnecessary full-resolution ray marching.

## 10.1 Volumetric lighting

Implement visible light scattering through participating media.

Support:

- Flashlight cones.
- Spotlights.
- Point lights.
- Directional lighting when available.
- Emergency lighting.
- Light shafts through vents and openings.
- Weapon flashes.
- Electrical sparks.
- Flames.
- Explosions.
- Dynamic occluders.
- Volumetric shadows.

Important visual scenarios:

1. A flashlight illuminating suspended dust in a dark corridor.

2. A moving object crossing a flashlight beam and correctly
   interrupting the illuminated volume.

3. Light passing through a ventilation grille.

4. An emergency light rotating through smoke.

5. A muzzle flash briefly illuminating surrounding smoke.

6. A laser or electrical arc interacting with the atmosphere.

7. Light entering a room through an opening door.

The volume must respond to geometry and lighting in world space.

Do not implement the flashlight as a simple transparent cone
attached to the camera.

The light beam should exhibit:

- Smooth angular attenuation.
- Appropriate distance falloff.
- View-dependent scattering.
- Geometry-dependent visibility.
- Smooth transitions.
- Controlled temporal accumulation.
- Appropriate interaction with reflective surfaces.

Provide a low-cost path for short-lived transient sources.

Investigate reuse of existing shadow maps, shadow visibility,
BVH structures and ray queries.

Do not trace an unrestricted number of rays for every froxel
and every visible light.

## 10.2 Volumetric fog

Support reusable environment types:

- Global distance fog.
- Height-dependent fog.
- Low-lying ground fog.
- Local fog boxes.
- Local fog spheres.
- Steam volumes.
- Smoke volumes.
- Suspended dust.
- Underwater media.
- Optional animated density noise.

Different environments must support independent:

- Density.
- Color.
- Absorption.
- Scattering.
- Anisotropy.
- Height falloff.
- Noise strength.
- Noise scale.
- Movement direction.
- Movement speed.
- Boundary softness.
- Local light response.

Provide appropriate defaults for future indoor and outdoor games.

Avoid assumptions specific to one camera type or one game.

## 10.3 Preserve original game fog

The renderer must be able to coexist with original game fog.

Investigate whether the game already applies distance-based
color changes or baked fog contributions.

Avoid applying fog twice.

Provide explicit policies for:

- Preserve original fog.
- Enhance original fog.
- Replace original fog when the original parameters are known.
- Combine local volumes with original distant fog.

Do not expose missing geometry beyond the original visibility
or draw distance.

Future game adapters may rely heavily on fog to hide incomplete
geometry, section streaming and original culling boundaries.

The generic system must support these requirements.

## 10.4 Alien Resurrection integration

Alien Resurrection should remain dark and relatively clear
in ordinary indoor areas.

Do not fill every corridor with visible gray fog.

Use subtle participating media that becomes apparent primarily
when illuminated.

Prefer:

- Very low ambient density.
- Localized steam.
- Localized smoke.
- Subtle flashlight scattering.
- Stronger scattering around relevant environmental effects.
- Controlled visibility near emergency lighting.

Do not introduce a thick universal haze.

Do not wash out the current OLED color grading.

Do not destroy deep blacks.

Do not obscure enemies, pickups, doors or mandatory gameplay
information beyond the original artistic intent.

Use original game data and environmental conditions whenever
possible.

Document any manually authored room-specific adjustments.

Keep them outside the generic volumetric implementation.

## 10.5 Temporal stability

The volumetric system must handle:

- Rapid camera movement.
- Sudden light changes.
- Flashlight activation and deactivation.
- Weapon flashes.
- Rapidly moving particles.
- Moving enemies.
- Door movement.
- Camera cuts.
- Save-state loading.
- Level transitions.
- Resolution changes.
- Teleports.
- Display mode changes.

Investigate:

- World-space history reprojection.
- Depth rejection.
- Neighborhood clamping.
- Light-change rejection.
- Per-volume history rejection.
- Disocclusion detection.
- Exposure correction.
- Stable sampling patterns.
- Blue-noise or equivalent sampling.
- Reactive masks for transient lights.

Prevent:

- Long-lived ghost trails.
- Flashlight lag.
- Bright residual clouds.
- Visible froxel boundaries.
- Excessive noise.
- Temporal flickering.
- Light leaking through walls.
- Fog appearing in front of opaque surfaces.

Reset or invalidate history only where necessary.

Use renderer-owned randomness that never advances the original
game's RNG state.

---

# 11. Phase H — Standalone Reborn Engine Technology Demo

This is a major required deliverable.

Create a standalone interactive graphics demonstration,
visual regression environment and reproducible benchmark.

Working title:

Reborn Engine — Technology Demo

Suggested internal scene name:

Research Station

The demonstration must:

- Run without a game disc.
- Run without original PlayStation executables.
- Run without a PlayStation BIOS.
- Run without Alien Resurrection data.
- Use original, procedural or appropriately licensed assets.
- Be legally redistributable with the project.
- Use the actual production Reborn renderer.
- Exercise the actual production shaders.
- Support production graphics settings.
- Support production rendering backends.
- Support the new atmospheric and lighting systems.
- Run on Steam Deck.
- Support mouse, keyboard and gamepad.
- Support automated deterministic benchmarks.
- Support repeatable screenshot and diagnostic capture.

Do not build an unrelated demo in another engine.

Do not implement separate simplified graphical effects exclusively
for the demonstration.

The demo must exercise the same renderer code used by the game.

The demonstration should also validate that the new renderer
features can operate independently of Alien Resurrection.

## 11.1 Demo visual direction

Create an original abandoned industrial research facility.

The scene should combine:

- Retro-futuristic industrial architecture.
- Dark science-fiction atmosphere.
- Modular metal walls.
- Exposed pipes.
- Ventilation systems.
- Mechanical doors.
- Cable trays.
- Floor grilles.
- Machinery.
- Storage areas.
- Observation windows.
- Emergency lighting.
- Electrical equipment.
- Steam outlets.
- Reflective and rough surfaces.
- A partially flooded maintenance area.
- An exterior industrial courtyard.

Create original architecture and visual assets.

Do not reproduce existing copyrighted game environments,
characters, logos or recognizable movie scenes.

The visual direction should demonstrate the potential of
modernizing older low-polygon environments while preserving
their characteristic geometry and atmosphere.

Use a deliberate mixture of:

- Low-polygon geometry.
- Low-resolution textures.
- Higher-quality material descriptions.
- Modern lighting.
- Modern reflections.
- Physically motivated atmospheric effects.

Avoid an empty collection of disconnected developer test cubes.

The scene should feel like a cohesive, explorable environment.

Provide convincing scale, spatial composition and visual hierarchy.

No gameplay combat, enemy AI or campaign is required.

The purpose is technology demonstration and reliable testing.

## 11.2 Demo architecture and test zones

Create a connected environment containing at least the following
locations.

### Zone A — Black Chamber

Purpose:

- OLED black levels.
- Near-black visibility.
- HDR calibration.
- Exposure.
- Highlight clipping.
- Light leaks.

Include:

- A nearly black enclosed chamber.
- Dark geometric objects.
- Neutral calibration surfaces.
- Small controlled lights.
- Adjustable reference highlights.
- A door opening into a brightly lit area.

### Zone B — Service Corridor

Purpose:

- Flashlight.
- Volumetric lighting.
- Dynamic contact shadows.
- Moving occluders.
- Reflection stability.

Include:

- A long metallic corridor.
- Recessed wall panels.
- Ceiling pipes.
- Mechanical vents.
- A moving industrial shutter.
- A rotating fan.
- A slowly moving mechanical inspection arm.
- Alternating emergency lighting.
- Optional dust and steam.

Provide clear opportunities to observe light beams being
interrupted by moving geometry.

### Zone C — Power Distribution Room

Purpose:

- Particle lighting.
- Electrical sparks.
- Transient HDR highlights.
- Dynamic reflections.
- Lighting stress.

Include:

- Electrical cabinets.
- Exposed electrical components.
- Timed sparks.
- Short electrical arcs.
- Intermittent machinery.
- Local smoke.
- Animated warning lights.
- Reflective painted metal.
- Rough concrete.

Provide deterministic event sequences with adjustable density.

### Zone D — Ventilation Chamber

Purpose:

- Volumetric shadowing.
- Light shafts.
- Steam.
- Soft particle intersections.
- Temporal stability.

Include:

- Large rotating ventilation fans.
- Multiple grille patterns.
- Side lighting.
- Adjustable steam emitters.
- Moving shutters.
- Overlapping local fog volumes.
- Strong backlighting.

### Zone E — Wet Maintenance Hall

Purpose:

- Existing reflection rendering.
- Light scattering.
- Material response.
- Wet surfaces.
- Dynamic shadow interaction.

Include:

- Wet concrete.
- Metallic pipes.
- Shallow reflective puddles.
- Dry and wet versions of similar materials.
- Emergency lights.
- A moving lift or platform.
- Dripping particles.

Use existing reflection and material functionality.

Do not expand the current task into a complete fluid simulation.

### Zone F — Exterior Courtyard

Purpose:

- Future outdoor rendering compatibility.
- Distance fog.
- Height fog.
- Atmospheric perspective.
- Large-scale volumetric stability.
- Geometry visibility boundaries.

Include:

- An exterior industrial yard.
- Fences.
- Pipes.
- Distant industrial structures.
- Streetlights.
- An elevated walkway.
- Industrial silhouettes.
- Localized ground fog.
- Adjustable dense atmospheric fog.

Allow testing of long-distance visibility and controlled geometry
culling.

### Zone G — Material and Lighting Laboratory

Purpose:

- Isolated technical comparisons.
- Lighting correctness.
- Material response.
- Contact shadow quality.
- Reflection roughness.
- Tone mapping.

Include controlled surfaces representing:

- Rough concrete.
- Painted metal.
- Bare metal.
- Polished metal.
- Glass.
- Wet surfaces.
- Rubber.
- Plastic.
- Emissive panels.
- Matte reference surfaces.

Include:

- Reference spheres.
- Thin geometry.
- Small floating objects.
- Objects touching the floor.
- Objects approaching a wall.
- Moving light sources.
- Occlusion test geometry.

This zone may look more like a technical laboratory than the
other demonstration areas.

### Zone H — Combined Stress Test

Purpose:

Exercise the complete rendering pipeline simultaneously.

Include:

- Multiple moving mechanical objects.
- Reflective surfaces.
- Dynamic lights.
- Flashlight.
- Steam.
- Smoke.
- Electrical sparks.
- Contact shadows.
- Dense local volumetric lighting.
- Transient emissive effects.
- Multiple depth layers.
- Dynamic occlusion.
- Mixed static and moving geometry.

Provide scalable workload levels.

This zone should expose the actual limits of the renderer.

---

# 12. Demo interaction and controls

Provide an interactive first-person camera.

Support:

- Mouse look.
- Keyboard movement.
- Gamepad movement.
- Gamepad camera control.
- Optional free-flight camera.
- Adjustable movement speed.
- Collision-enabled exploration.
- No-clip inspection mode.
- Camera position bookmarks.
- Return to default camera.
- Immediate teleportation between test zones.
- Pause and resume of environmental animation.
- Single-step simulation.
- Slow-motion inspection.
- Freeze frame.
- Freeze camera without stopping the scene.

Provide a controller-friendly interface accessible on Steam Deck.

Reuse existing project UI infrastructure when appropriate.

Expose real-time controls for:

- Path Tracing.
- Ray traversal backend.
- Reflections.
- Existing dynamic shadows.
- Contact shadows.
- Volumetric lighting.
- Volumetric fog.
- Particle lighting.
- HDR.
- Exposure.
- Fog density.
- Scattering.
- Anisotropy.
- Volumetric quality.
- Particle density.
- Number of active lights.
- Shadow quality.
- Light intensity.
- Flashlight intensity.
- Flashlight angle.
- Steam intensity.
- Environmental animation.

Provide individual feature toggles and preset combinations.

Where an option genuinely requires restarting the renderer,
clearly indicate this.

Add an A/B comparison mode allowing immediate comparison of:

- Existing renderer versus new renderer.
- Individual feature enabled versus disabled.
- Hardware versus software traversal.
- Different quality presets.
- SDR versus HDR reference presentation where technically valid.

Implement a split-screen or movable comparison slider where
practical and accurate.

Do not duplicate expensive rendering work during ordinary gameplay.

---

# 13. Demo benchmark and deterministic replay

Implement repeatable automated camera paths.

Provide at least:

1. Short benchmark: approximately 30 seconds.

2. Standard benchmark: approximately 90 to 120 seconds.

3. Extended benchmark: approximately 5 minutes.

4. Stationary stress benchmark.

5. Rapid camera motion benchmark.

6. Individual zone benchmarks.

7. Cold-start benchmark.

8. Warm-cache benchmark.

9. Temporal stability benchmark.

10. Repeated traversal endurance test.

The demo simulation must be deterministic and independent of
host frame rate.

Use:

- Fixed simulation steps.
- Explicit random seeds.
- Scripted camera transforms.
- Scripted particle events.
- Scripted light changes.
- Deterministic object movement.
- Identical scene initialization.
- Stable test identifiers.

Implement two distinct benchmark modes.

### Real-time benchmark

Advance according to real elapsed time.

Measure actual achievable presentation performance.

Preserve the normal runtime execution path.

### Deterministic capture benchmark

Advance through a predefined sequence of simulation states.

Allow exact capture timestamps independent of host performance.

Use this for visual regression tests and algorithm comparisons.

Do not confuse deterministic capture speed with real gameplay FPS.

Provide command-line functionality equivalent to:

--demo
--demo-zone corridor
--demo-zone courtyard
--demo-zone stress
--demo-benchmark standard
--demo-benchmark extended
--demo-seed 12345
--demo-capture
--demo-headless
--demo-report
--demo-no-ui

Adapt exact names to existing command-line conventions.

Provide a standalone demo executable if this is practical without
duplicating renderer implementations.

Otherwise, provide a dedicated launch mode and packaging entry.

---

# 14. Self-contained performance and visual diagnostics

Implement a reusable diagnostic overlay.

Include relevant information such as:

- Actual FPS.
- Frame-time graph.
- CPU frame time.
- GPU frame time.
- Main thread time.
- Worker thread time.
- Current internal resolution.
- Display resolution.
- Graphics backend.
- Active ray traversal backend.
- Active HDR output.
- Active graphics preset.
- Light count.
- Particle count.
- Volumetric grid dimensions.
- Active fog volumes.
- Ray counts where measurable.
- Relevant BVH statistics.
- Temporal history status.
- GPU memory usage where available.
- Individual GPU pass timings.
- Current benchmark zone.
- Current benchmark timestamp.

Provide debug views for:

- Linear scene color.
- Depth.
- Normals.
- Material classification.
- Direct lighting.
- Indirect lighting.
- Reflections.
- Contact shadows.
- Particle illumination.
- Volumetric density.
- Volumetric scattering.
- Volumetric transmittance.
- Volumetric shadow visibility.
- Temporal history confidence.
- Reprojection rejection.
- HDR luminance.
- Clipping.
- Invalid pixels.

Keep the production cost of disabled diagnostics negligible.

Export machine-readable benchmark data.

Preferred formats:

- JSON.
- CSV.
- Optional self-contained HTML reports.

Include sufficient metadata to compare results between builds.

Provide automated comparison of two benchmark reports, including:

- Absolute differences.
- Percentage differences.
- Frame-time percentile changes.
- GPU pass regressions.
- CPU regressions.
- Memory changes.
- Energy changes when available.
- Visual comparison references.
- New failures.

---

# 15. Steam Deck performance engineering

Performance engineering must be integrated throughout development.

Do not implement all effects at maximum quality and postpone
Steam Deck testing until the end.

Measure each major feature independently.

## Initial optimization targets

The following are aspirational engineering budgets for the
additional GPU workload on Steam Deck:

- HDR processing: 0.3 ms or less.
- Additional contact shadows: 0.5 ms or less.
- Particle lighting: 0.4 ms or less.
- Combined volumetric lighting and fog: 1.3 ms or less.
- Total additional GPU workload: approximately 2.5 ms or less.

These are initial investigation targets.

They are not permission to exceed the actual available frame
budget.

The existing renderer may already consume nearly the entire
frame budget in demanding scenes.

Recover sufficient headroom through optimization where necessary.

Report actual measured costs.

## Steam Deck volumetric optimization

Investigate:

- Reduced XY froxel resolution.
- Logarithmic depth distribution.
- Adaptive depth range.
- Empty-region skipping.
- Light-volume intersection pruning.
- Tile and cluster light lists.
- Shared visibility information.
- Lower update frequency for static media.
- Temporal amortization.
- Checkerboard sampling where stable.
- Half-resolution or quarter-resolution integration.
- Bilateral depth-aware reconstruction.
- FP16 arithmetic and storage.
- Appropriate workgroup dimensions.
- Early rejection.
- Compact buffer representations.
- Texture cache locality.
- Bandwidth reduction.

## General renderer optimization

Investigate:

- Reuse of existing shadow results.
- Avoiding duplicate ray traversal.
- Redundant material reads.
- Resource lifetime and reuse.
- GPU synchronization.
- Render pass merging.
- Descriptor management.
- Pipeline state caching.
- Shader specialization.
- Unnecessary barriers.
- Async preparation.
- Scene buffer updates.
- CPU/GPU overlap.
- Unnecessary resource clearing.
- Shader register pressure.
- Divergent loops.
- Memory bandwidth.
- GPU occupancy.

Preserve existing successful Steam Deck optimizations.

Do not introduce frequent readbacks or CPU waits for GPU queries.

## Memory goals

Track incremental memory cost of every new subsystem.

Prefer persistent reusable resources.

Avoid per-frame heap allocations.

Prevent unbounded caches.

Ensure resource cleanup after:

- Resolution changes.
- Renderer switching.
- Preset switching.
- Window recreation.
- Level transitions.
- Demo restarts.
- Save-state loads.
- Application shutdown.

Verify memory stability during extended benchmarks.

---

# 16. Graphics quality presets

Provide meaningful, configurable quality tiers.

Suggested presets:

## Original / Vanilla

- Preserve original game presentation.
- No newly introduced gameplay-affecting modifications.
- New effects disabled.

## Reborn Classic

- Preserve the existing Reborn visual configuration.
- Allow direct comparison with the pre-task renderer.

## Reborn Steam Deck

- Target original approximately 59.83 FPS gameplay rate.
- Preserve existing image quality where possible.
- Enable optimized volumetric lighting.
- Enable optimized contact shadows.
- Enable optimized particle lighting.
- Enable appropriate atmosphere.
- Support native HDR when available.
- Preserve Path Tracing and reflections.

## Reborn Balanced

- Higher volumetric resolution.
- Increased lighting budgets.
- Higher temporal stability.
- Improved shadows and reflections where appropriate.

## Reborn Ultra

- High-quality volumetric lighting.
- Higher sampling budgets.
- More accurate contact shadows.
- Higher-quality light visibility.
- Higher transient-light budgets.
- High-quality HDR rendering.

## Custom

- Allow individual settings.
- Preserve existing user configuration infrastructure.
- Clearly indicate meaningful performance costs.

Do not create an excessive number of confusing user-facing
developer settings.

Keep advanced technical controls available in the demo and
developer interface.

Before enabling new features by default for existing users,
verify performance and visual compatibility.

Existing configurations must migrate safely.

---

# 17. Visual quality requirements

The new rendering should preserve the existing artistic direction.

Alien Resurrection: Reborn is intentionally tuned for dark,
atmospheric OLED presentation.

The following are unacceptable:

- Global gray haze.
- Excessive bloom.
- Excessive fog.
- Fake-looking flashlight cones.
- Unmotivated lights.
- Uniformly glowing surfaces.
- Uncontrolled brightness.
- Excessively shiny environments.
- Plastic-looking materials.
- Crushed near-black detail.
- Raised OLED black levels.
- White clipping.
- Excessive contact shadow darkening.
- Temporal trails.
- Unstable reflections.
- Visible volumetric grid patterns.
- Light leaking through solid geometry.
- Particle lighting popping.
- Bright effects persisting after their sources disappear.
- Unintentional changes to original gameplay visibility.

Perform visual inspection of both still frames and motion.

Capture native-resolution screenshots.

Compare:

- Effect disabled.
- Effect enabled.
- Current baseline.
- Final implementation.
- Steam Deck quality.
- Higher quality.

Inspect dark scenes at multiple exposure levels for diagnostic
purposes without changing production exposure.

Use motion sequences to evaluate:

- Temporal stability.
- Camera movement.
- Ghosting.
- Noise.
- Flickering.
- Dynamic shadow behavior.
- Particle transitions.
- Volumetric reprojection.

When automated visual analysis tools are available, use them.

Do not rely exclusively on numerical image metrics.

Create reproducible visual comparison sheets for the most
important scenes.

---

# 18. Gameplay preservation requirements

Graphical development must never alter original or existing
Reborn simulation behavior unintentionally.

Do not modify:

- Original CPU scheduling.
- Original gameplay frame-step behavior.
- Existing Reborn gameplay timing.
- AI.
- Enemy movement.
- Weapons.
- Damage.
- Inventory.
- Animation state machines.
- Original particle simulation.
- Collision detection.
- Spawn logic.
- Mission scripts.
- Save game progression.
- Original RNG progression.
- Existing balance configuration.

Use read-only extraction of gameplay information whenever possible.

The renderer must never advance game simulation simply to collect
information for visual effects.

New renderer animation and random sampling must use independent
renderer-owned state.

Preserve existing deterministic gameplay tests.

Run before-and-after comparisons with all new effects enabled
and disabled.

Compare available gameplay traces and memory checkpoints.

Investigate any unexpected divergence.

---

# 19. Testing matrix

Test existing game functionality and the standalone demo.

## Rendering configurations

Where supported and available, test:

- Vulkan software traversal.
- Vulkan Ray Query.
- Direct3D 12.
- Existing Metal path.
- Path Tracing enabled and disabled.
- Reflections enabled and disabled.
- Existing shadows enabled and disabled.
- Contact shadows enabled and disabled.
- Particle lighting enabled and disabled.
- Volumetric lighting enabled and disabled.
- Volumetric fog enabled and disabled.
- HDR enabled and disabled.
- Multiple internal resolutions.
- Multiple MSAA levels.
- Relevant combinations of graphics settings.

## Runtime transitions

Test:

- Game start.
- Demo start.
- Game to menu.
- Demo restart.
- Loading a save.
- Loading a quick save.
- Camera transitions.
- Rapid flashlight toggling.
- Rapid camera movement.
- Door transitions.
- Section transitions.
- Resolution changes.
- Graphics preset changes.
- Fullscreen transitions.
- Alt-Tab.
- Controller disconnect and reconnect.
- Steam Deck suspend and resume where available.

## Long-duration stability

Perform extended repeatable test routes.

Check:

- Memory leaks.
- GPU resource growth.
- Shader compilation stalls.
- Descriptor exhaustion.
- Accumulation corruption.
- Temporal history degradation.
- Increasing frame times.
- Excessive thermal throttling.
- Resource invalidation.
- Audio interruption.
- Unexpected crashes.

## Platform verification

Clearly distinguish actual test environments:

- Physical Steam Deck OLED.
- Physical Windows laptop.
- Native Linux desktop.
- Virtual machine.
- Container.
- Software rendering.
- Remote execution.
- Unavailable platform.

Never claim physical hardware validation based solely on a
desktop simulation or successful compilation.

---

# 20. Steam Deck acceptance protocol

Use the existing authorized Steam Deck testing infrastructure
if it is available in the development environment.

Preserve the user's current installation, saves, graphics settings
and existing working builds.

Use isolated test installations and test profiles.

Do not modify global SteamOS configuration, system clocks,
TDP settings, driver configuration or unrelated user files.

Use existing authorized deployment and diagnostic methods.

For each important benchmark:

1. Establish the current production baseline.
2. Execute the candidate build under matching conditions.
3. Repeat the baseline.
4. Repeat the candidate.
5. Record hardware conditions and thermal state.
6. Compare CPU and GPU frame times.
7. Compare actual presentation intervals.
8. Compare power consumption when measurable.
9. Compare image quality.
10. Investigate outliers.

Use multiple paired runs rather than relying on one favorable
measurement.

Target at least three representative paired measurements for
important final performance comparisons where practical.

Test cold and warm execution separately.

Ensure the final Steam Deck preset sustains the existing gameplay
target in representative production game scenes.

Aim for:

- Approximately 59.83 FPS where appropriate.
- Consistent pacing at the selected display configuration.
- No sustained missed deadlines.
- No new recurring frame-time spikes.
- No significant regression in input responsiveness.
- No audio underruns caused by rendering work.
- No unexplained increase in power consumption.
- Stable memory use.

Treat 16.7 ms as the approximate rendering budget for 60 FPS.

Account for the actual display refresh rate and presentation
behavior when interpreting frame intervals.

The separate extreme stress test is allowed to expose limits
beyond normal production workloads.

Do not hide its results.

If a particular target cannot be achieved:

- Identify the limiting pass.
- Quantify the remaining cost.
- Investigate alternative implementations.
- Measure quality/performance trade-offs.
- Continue optimization.
- Clearly document any remaining limitation.

Do not claim stable 60 FPS based solely on average frame rate.

---

# 21. Build and packaging

Maintain existing supported game build configurations.

Add the standalone technology demo to the existing build system.

Provide appropriate build targets or launch modes.

The demo must be usable independently from the game.

Preferred Windows artifacts:

AlienResurrectionReborn.exe
RebornEngineDemo.exe

Preferred Linux artifacts:

AlienResurrectionReborn
RebornEngineDemo

Preserve existing naming if the current repository uses a
different established convention.

Provide:

- Windows build instructions.
- Linux build instructions.
- Steam Deck launch instructions.
- Shader compilation instructions.
- Demo controls.
- Benchmark commands.
- Graphics configuration documentation.

The standalone demo package must not require original game data.

Keep demo assets clearly separated from proprietary game
resources.

Document the origin and license of every externally sourced
demo asset.

Prefer original procedural assets and original authored assets.

Do not introduce unnecessary online dependencies.

The demo must remain usable offline.

---

# 22. Documentation and research deliverables

Create or update:

docs/reborn-engine/ROADMAP.md
docs/reborn-engine/ARCHITECTURE.md
docs/reborn-engine/BASELINE.md
docs/reborn-engine/LIGHT_SYSTEM.md
docs/reborn-engine/HDR.md
docs/reborn-engine/CONTACT_SHADOWS.md
docs/reborn-engine/PARTICLE_LIGHTING.md
docs/reborn-engine/VOLUMETRICS.md
docs/reborn-engine/TECHNOLOGY_DEMO.md
docs/reborn-engine/BENCHMARKS.md
docs/reborn-engine/STEAM_DECK.md
docs/reborn-engine/PORTABILITY.md
docs/reborn-engine/KNOWN_LIMITATIONS.md
docs/reborn-engine/PROGRESS.md

Adapt documentation structure to existing project conventions
if equivalent files already exist.

Document:

- Technical architecture.
- Rendering algorithms.
- Mathematical assumptions.
- Coordinate systems.
- Color spaces.
- GPU resources.
- Feature dependencies.
- Quality settings.
- Backend differences.
- Performance measurements.
- Known artifacts.
- Rejected optimization approaches.
- Remaining limitations.
- Future game integration requirements.

Keep a development record of unsuccessful experiments.

Avoid repeating previously rejected optimization approaches
without new evidence or a different implementation strategy.

---

# 23. Implementation order

Use the following suggested engineering sequence.

## Milestone 0 — Baseline

- Inspect the repository.
- Preserve the current working state.
- Build the project.
- Record existing visual and performance results.
- Establish reproducible benchmark routes.
- Audit existing features.

## Milestone 1 — Portability foundation

- Define reusable renderer boundaries.
- Introduce the generic scene provider where needed.
- Isolate game-specific extraction.
- Preserve existing production behavior.
- Establish a minimal independent demo scene.

## Milestone 2 — Technology demo foundation

- Implement interactive camera controls.
- Implement original procedural environment geometry.
- Implement deterministic scene simulation.
- Implement camera routes.
- Implement diagnostic output.
- Confirm that the production renderer works without the game.

## Milestone 3 — HDR and color pipeline

- Audit the existing color pipeline.
- Implement linear HDR-aware composition.
- Implement SDR compatibility.
- Implement supported HDR output.
- Add calibration and diagnostics.
- Validate on available displays.

## Milestone 4 — Unified lights and particle lighting

- Extend reusable light descriptions.
- Integrate existing light extraction.
- Implement transient lighting.
- Implement particle illumination.
- Implement importance selection and clustering.
- Validate in both the game and demo.

## Milestone 5 — Contact shadows

- Audit existing occlusion.
- Implement missing contact shadow capabilities.
- Validate grounding and shadow stability.
- Optimize traversal and visibility reuse.

## Milestone 6 — Volumetric atmosphere

- Implement shared volumetric infrastructure.
- Implement scattering and extinction.
- Implement flashlight and environment interaction.
- Implement local fog volumes.
- Implement temporal stabilization.
- Integrate shadow visibility.
- Complete outdoor fog support.

## Milestone 7 — Complete technology demo

- Complete all test zones.
- Improve visual composition.
- Implement benchmark presets.
- Implement comparison tools.
- Finish controller-friendly interaction.
- Produce repeatable validation captures.

## Milestone 8 — Steam Deck optimization

- Profile all combined effects.
- Recover necessary CPU and GPU headroom.
- Measure frame-time distributions.
- Optimize bandwidth and resource use.
- Tune Steam Deck quality.
- Verify existing game routes.
- Verify demo routes.
- Measure power and stability.

## Milestone 9 — Final regression and delivery

- Run existing regression tests.
- Run new graphics tests.
- Validate simulation preservation.
- Perform visual comparisons.
- Build final test packages.
- Complete documentation.
- Produce the final report.

Performance testing must occur throughout the milestones,
not exclusively during Milestone 8.

---

# 24. Autonomous execution and persistence

This is a long-running engineering project.

Work autonomously through the available implementation stages.

Do not end the task after the initial audit.

Do not stop after implementing only the demonstration framework.

Do not stop after implementing only one of the five graphical
features.

Do not repeatedly ask for confirmation of ordinary engineering
decisions.

If a technical implementation fails:

- Diagnose the failure.
- Identify the cause.
- Investigate alternative approaches.
- Implement a correction.
- Repeat validation.

If a specific platform or physical device is unavailable,
continue all independent work.

Do not fabricate test results.

Preserve a persistent progress file across development sessions.

For each milestone, track:

- Pending.
- Investigating.
- Implementing.
- Compiled.
- Functionally tested.
- Visually inspected.
- Performance tested.
- Hardware verified.
- Blocked.
- Completed.

Record exact continuation instructions when a session ends.

Maintain small, coherent commits or equivalent reviewable changes.

Keep existing user modifications intact.

Do not push external changes, publish releases, create public
packages or modify remote repositories without authorization.

Do not overwrite existing working installations or personal
save files.

---

# 25. Final acceptance criteria

The task is considered successfully implemented when:

1. The existing game continues to build and run.

2. The previous renderer configuration remains available
   for comparison and rollback.

3. Volumetric lighting is implemented and visibly interacts
   with relevant lights and geometry.

4. Volumetric fog supports global and local media.

5. HDR uses a genuine high-dynamic-range presentation path
   on verified supported systems.

6. SDR compatibility is preserved.

7. Contact shadows improve missing local grounding without
   excessive darkening.

8. Particle lighting supports transient emissive effects and
   appropriate illuminated particles.

9. The five features work together coherently.

10. New effects respect the existing dark OLED-oriented
    artistic direction.

11. Existing Path Tracing, shadows, reflections and texture
    quality remain functional.

12. New rendering systems do not modify gameplay state.

13. New rendering systems are separated from game-specific
    extraction logic.

14. The technology demo runs without original game files.

15. The demo uses the production renderer.

16. The demo contains all required test environments.

17. The demo supports interactive visual inspection.

18. The demo supports deterministic automated benchmarks.

19. Performance reports are reproducible.

20. The Steam Deck production configuration preserves the
    existing target performance in verified representative
    gameplay scenes.

21. Remaining limitations are explicitly documented.

22. A future game adapter can use the new rendering features
    without rewriting their core algorithms.

---

# 26. Final engineering report

Provide a detailed final report containing:

- Summary of implemented functionality.
- Architecture changes.
- Important source files.
- Build and launch instructions.
- Demo instructions.
- Graphics configuration.
- Before-and-after screenshots.
- Visual comparison sheets.
- Benchmark results.
- GPU pass costs.
- CPU cost changes.
- Memory usage changes.
- Actual Steam Deck results.
- Actual Windows results.
- HDR verification status.
- Regression test results.
- Remaining issues.
- Recommended follow-up tasks.

Include a comparison table with:

Feature
Previous implementation
New implementation
Visual improvement
CPU cost
GPU cost
Memory cost
Steam Deck verification
Known limitations

Include separate benchmark results for:

- Existing game baseline.
- Existing game with each new feature individually enabled.
- Existing game with all new features enabled.
- Standalone demo.
- Combined stress test.
- Hardware ray traversal.
- Software ray traversal.

Clearly distinguish functional implementation from verified
production readiness.

Do not present estimates as measurements.

Do not claim complete portability before it has been demonstrated
through an independent scene provider.

---

# 27. Final design philosophy

Reborn Engine should preserve the identity of classic games
while restoring graphical possibilities that were unavailable
on their original hardware.

The renderer should be:

- Portable.
- Efficient.
- Modular.
- Deterministic where appropriate.
- Artistically controllable.
- Scalable.
- Hardware-independent where practical.
- Suitable for integrated graphics.
- Suitable for Steam Deck.
- Suitable for OLED displays.
- Suitable for future game integrations.

The objective is convincing lighting, atmosphere, depth,
material response and visual coherence.

Avoid adding effects merely because they are technically possible.

Every effect should have a visual purpose.

The standalone technology demo must become a permanent engineering
tool for the continuing development of Reborn Engine.

Begin with the repository audit and baseline measurements,
then proceed with actual implementation.
