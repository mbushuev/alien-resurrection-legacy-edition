# AURIGA · campaign lab

Choose **Live Scene / AURIGA** with the US disc (SLUS-00633), or start from a writable directory with an isolated profile. The game reads its own rooms, original actor definitions and encounter scripts. Distribute neither the disc nor private save states. See [MERIDIAN](../showcase/README.md) for the independent public facility.

```text
AlienResurrectionReborn --auriga --disc PATH --save-dir PROFILE --renderer hw --gpu-driver vulkan
```

Space pauses and resumes. Esc leaves the demo. B toggles timed flashlight cues. In the standalone mist study B switches both the orbiting lamp and mist. Tab ends camera direction and returns control at the actual player anchor, which can be several metres from the camera. The demo runs once. Loading cards identify section changes. These are separate locations in the campaign.

## Route v5

Launching from the menu retains the selected graphics settings. Explicit AURIGA command lines use a reproducible Reborn preset (3x, MSAA 2x, MMPX 4x, AF 16x), overridable by later rendering options. The main route uses normal gameplay light sources, shadows, colour grading and optics. Its director controls the cuts, fades and flashlight timing.

The director samples position and focus at fixed guest refresh intervals. The table uses nominal 60 Hz and excludes disc loading. Full runs have 4980 ticks across 12 shots. Elapsed time varies with the host, display cadence and loading. Separate chapter starts have their own guest initialization and actor allocation order. On the opening turn the hidden player stays in the visible room until the fade reaches black. The gate arms at tick 205 and the hall trigger fires at 213. The view fades back in after the actors spawn. The chase clock after tick 240 is unchanged. Compare v5 only with the same route.

| Command instead of `--auriga` | Section | Shot time | What to inspect |
| --- | --- | --- | --- |
| `--auriga-hall` | 1.1 | 0–14 s | Opening fade, guards with their pursuer behind, reverse angle with the warrior on the ceiling and both runners ahead, landing, pursuit and four seconds looking at the paired monitors |
| `--auriga-incident` | 1.2 | 14–25 s | Gantry, overlapping silhouettes, crate explosion and knockback in the same frame |
| `--auriga-corridor` | 2.1 | 25–55 s | Landing, lit ventilation duct and feeding room |
| `--auriga-ambush` | 2.1 | 42–55 s | Feeding sequence only, based on the actor placement in the slot 01 reference |
| `--auriga-dive` | 9.3 | 55–83 s | Continuous descent, submerged turn and ascent in the pump room, then hatching, a leap and first-person attachment in the egg room |

The player passes through the airlock trigger off camera. The chase starts during the end of the first fade. The separate camera temporarily lends its position, basis and portal root to the guest renderer. AI sees an anchored player. The player is protected outside the hatching shot. Once the facehugger attaches the native game takes over the view and foreground animation. In the feeding room the game allocates its warrior in the feeding state over the existing body. This avoids running the earlier guard trigger at the same time. No save file is opened for this setup. The basin uses the actual water mesh. Player immersion initializes the ripple buffer before the camera enters the wet room. The image retains the native underwater colour and distortion.

### Separate routes

- `--auriga-displays` follows the 10 second chase with a separate 18 second survey of the hall. The paired monitors are opposite the long strip under the grille. Inspect ticks 0796 and 1546. This route has no extra lights.
- `--auriga-study` stages the original feeding actor in the mission 2 landing with two crossing plumes and one moving point light. This 18 second experiment is the only route with a synthetic source and smoke. The surfaces and actor use the regular shadow and reflection passes. Mist is a bounded analytic scattering approximation.
- `--auriga-stress` (v3) plays the 10 second hall pursuit with the flashlight on, then the 11 second gantry and explosion with normal cues. The load between sections is excluded. Expect 1258 intervals. `--auriga-stress-v1` is solely for old reports with the 18 second empty hall sweep. Keep results for different routes separate.

## Measurement

Use a fresh output directory with an existing parent. Run each command with the same build options, profile, display mode and GPU backend. Keep the window size constant. Commands assume the executable is on PATH.

```text
AlienResurrectionReborn --auriga --disc PATH --save-dir PROFILE --renderer hw --gpu-driver vulkan --fullscreen --auriga-benchmark paced-A
AlienResurrectionReborn --auriga --disc PATH --save-dir PROFILE --renderer hw --gpu-driver vulkan --headless --auriga-capture visual-A
AlienResurrectionReborn --auriga --disc PATH --save-dir PROFILE --renderer hw --gpu-driver vulkan --headless --auriga-capture visual-B --auriga-reference
python tools/validation/check_auriga.py paced-A
python tools/validation/check_auriga.py visual-A --compare visual-B --html comparison.html
```

- The Windows timing script starts fullscreen. Pass `--require-fullscreen` to `tools/validation/check_auriga.py` to reject windowed runs. Check `fullscreen`, `width`, `height` and `consistent_output` in report.json. For scripted fullscreen runs add `--fullscreen --window-test --frames 14000` with an explicit `--renderer hw` and `--save-dir`. Without `--fullscreen` the automated benchmark window has a fixed size. The benchmark uses the paced display loop. Esc interrupts the report. Camera controls and setting changes are locked. Frame times measure wall time between host frame ends. They include pacing. They do not measure monitor scanout or input latency. The first frame of each section has no preceding sample. A complete standard pass has 4976 intervals. At the end of a presented run the report includes the SDL swapchain format, chosen composition, available HDR output encodings and window state when available. These describe the final display. Offscreen captures have no swapchain and report null. Use `--output auto|sdr|scrgb|pq` and check the actual mode with `check_auriga.py RUN --require-fullscreen --require-output scrgb`. The request alone does not prove the monitor accepted HDR. See [HDR, OLED and FP16 proofs](reborn-engine/HDR.md).
- Read `summary.txt`, `report.json` and `frames.csv` together. Late means more than the pacing period plus 1 ms. CPU preparation and submission columns include driver work and waits. A GPU duration is left null when unavailable. In a separate process set `REBORN_RQ_TIMING=1` in an empty working directory for optional Vulkan layer command timings in `ticks.csv`. These cover recorded command buffers only.
- Headless capture reads back the internal display target at scripted ticks. Its throughput is unrelated to paced FPS. B keeps the same renderer and route, omitting the flashlight cues. To compare optical streaks alone use `--lens-flares` and `--no-lens-flares` on otherwise identical passes. Use the HTML slider to wipe between matching frames. Keep the two directories next to the HTML file.
- To compare timings use `--compare paced-B` with the first report. Use `--identical` with two capture runs as a strict PNG check. Matching ticks alone do not imply bit-identical images, especially across different backends.
- `--auriga-hold` fixes the view at the midpoint of each shot while the world continues. `--auriga-sweep` pans rapidly around it. `--rt-backend software` selects software traversal in the hardware renderer. These are separate workloads with different visibility.

On Windows put [Auriga-Benchmark.cmd](../tools/validation/Auriga-Benchmark.cmd) and [check_auriga.py](../tools/validation/check_auriga.py) beside the executable with the disc in a sibling ISO folder. Double-click the command file for the standard pass. Arguments include `study`, `stress`, `hall`, `displays`, `blast`, `short` (30 s), `ambush`, `dive`, `repeat` (two launches), `extended` (three), `endurance` (ten), `fixed`, `sweep`, `software`, `gpu`, `reference`, `capture` and `comparison`. Repeated launches keep OS and driver caches intact. They do not test leaks across multiple passes inside one process.

## Checking a changed rail

In a private working directory use the full `--auriga` call above with `--headless --frames 10700 --dump-ram 2200:hall.ram --dump-ram 4190:incident.ram --dump-ram 5940:corridor.ram --dump-ram 8790:dive.ram`. Then run `python tools/validation/check_auriga_camera.py hall.ram incident.ram corridor.ram dive.ram` with NumPy. The check reads the C keys, verifies timing and pitch, and intersects consecutive positions with local MAP triangles for all 15 tracks and expects the two actual water crossings near ticks 300 and 840 of the basin. The camera after attachment belongs to the guest. Optionally append `--chase hall.log` to the Python command, using the log of a separate `--auriga-hall --headless --trace-actors` run with the same US disc. This checks horizontal aim at the pursuer and both runners. The lab thresholds are 90% of chase ticks near the warrior and 50% including both runners. These are view-direction tests only. Discard the private RAM files after validation. Always inspect the actual rendered shots for near-plane and actor clipping. Use no more than 64 individual `--shot` requests per invocation.

See the [v5 measurements](research/2026-12-29-light-transport.md) and [earlier research log](research/2026-12-29-auriga-v3.md) for measured runs, rejected drafts and limitations.
