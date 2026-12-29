# Reborn Engine progress

The [complete design brief](ROADMAP.md) records the proposed work and acceptance criteria. This page tracks implementation separately. Numbers below follow section 23. Last audit 2026-12-29 on reborn-dev, starting at 5914a76.

| Milestone | Current evidence | Open checks |
| --- | --- | --- |
| 0 · Baseline | [AURIGA captures, frame times and test controls](../AURIGA.md), [pre-change notes](../research/2026-12-29-auriga-v3.md) | Repeat on each target and after driver changes |
| 1 · Portability | [Renderer boundaries](../ARCHITECTURE.md), game extraction in stage6_gpu.c and section_scene.c, separate native scene provider | Shared light descriptors, consistent physical units and cross-backend checks |
| 2 · Independent demonstration | [MERIDIAN](../../showcase/README.md) has its own scene, controlled capture and benchmark | Run comparative visual and performance tests after shared shader changes |
| 3 · HDR and OLED | [FP16 resolve and output](HDR.md), HD UI, calibration, automatic fallback, [Windows Vulkan measurements](../research/2026-12-30-hdr.md) | Linearize remaining native blends where safe, check other platforms and actual panels, recheck long frames |
| 4 · Lighting | Existing game emitter list, transient patches, area panels and beam. Live palette and baked vertex-colour detection, finite strip projections, local light scattering and per-section fixture traces | Verify transient light selection and particle response to surrounding lights. No generalized particle system sign-off |
| 5 · Contacts | Receiver plane tests, PCF and traced visibility with separate contact filtering. [Test records](../research/2026-12-29-light-transport.md) | More moving thin silhouettes, sloped walls, controls for hardware and software ray traversal |
| 6 · Atmosphere | Beam integration, bounded local scattering and distinct native volume. Study only has a moving test source and mist | Shared fog volumes, extinction, occlusion through the entire column and reprojection |
| 7 · Demonstration and QA | Game route and stress test run in the actual game. MERIDIAN is the independent public route | Broader deterministic regression coverage and calibration scenes |
| 8 · Steam Deck | [Pass timings](../research/2026-12-29-deck-passes.md), [previous margin](../research/2026-12-29-deck-margin.md) | Re-measure this revision on-device including power and sustained performance |
| 9 · Release | [Build](../BUILDING.md) and [setup](../LOCAL_SETUP.md) | Full matrix, reproducible packaging and acceptance tests |

For visual comparisons use matching checkpoints. For speed compare the same paced route, display mode, dimensions, renderer and settings. Report outliers even when the average reaches the cap. Never treat offline capture speed, an isolated pass or a desktop number as a Steam Deck result.
