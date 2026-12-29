# AURIGA · campaign lab

Choose **Live Scene / AURIGA** with the US disc (SLUS-00633), or start from a writable directory with an isolated profile. The game reads its own rooms, original actor definitions and encounter scripts. Distribute neither the disc nor private save states. See [MERIDIAN](../showcase/README.md) for the independent public facility.

```text
AlienResurrectionReborn --auriga --disc PATH --save-dir PROFILE --renderer hw --gpu-driver vulkan
```

Space pauses and resumes. Esc leaves the demo. B toggles timed flashlight cues. In the standalone mist study B switches both the orbiting lamp and mist. Tab ends camera direction and returns control at the actual player anchor, which can be several metres from the camera. The demo runs once. Loading cards identify section changes. These are separate locations in the campaign.

## Route v3

Launching from the menu retains the selected graphics settings. Explicit AURIGA command lines use a reproducible Reborn preset (3x, MSAA 2x, MMPX 4x, AF 16x), overridable by later rendering options. The main route uses normal gameplay light sources, shadows, colour grading and optics. Its director controls the cuts, fades and flashlight timing.

The director samples position and focus at fixed guest refresh intervals. The table uses nominal 60 Hz and excludes disc loading. Full runs have 4740 ticks across 11 shots. Elapsed time varies with the host, display cadence and loading. Separate chapter starts have their own guest initialization and actor allocation order.

| Command instead of `--auriga` | Section | Shot time | What to inspect |
| --- | --- | --- | --- |
| `--auriga-hall` | 1.1 | 0–10 s | Opening fade, guards with their pursuer behind, reverse angle with the warrior on the ceiling and both runners ahead, landing and pursuit |
| `--auriga-incident` | 1.2 | 10–21 s | Gantry, overlapping silhouettes, crate explosion and knockback in the same frame |
| `--auriga-corridor` | 2.1 | 21–51 s | Landing, lit ventilation duct and feeding room |
| `--auriga-ambush` | 2.1 | 38–51 s | Feeding sequence only, based on the actor placement in the slot 01 reference |
| `--auriga-dive` | 9.3 | 51–79 s | Continuous descent, submerged turn and ascent in the pump room, then hatching, a leap and first-person attachment in the egg room |

The player passes through the airlock trigger off camera. The chase starts during the end of the first fade. The separate camera temporarily lends its position, basis and portal root to the guest renderer. AI sees an anchored player. The player is protected outside the hatching shot. Once the facehugger attaches the native game takes over the view and foreground animation. In the feeding room the game allocates its warrior in the feeding state over the existing body. This avoids running the earlier guard trigger at the same time. No save file is opened for this setup. The basin uses the actual water mesh. Player immersion initializes the ripple buffer before the camera enters the wet room. The image retains the native underwater colour and distortion.

### Separate routes

- `--auriga-study` stages the original feeding actor in the mission 2 landing with two crossing plumes and one moving point light. This 18 second experiment is the only route with a synthetic source and smoke. The surfaces and actor use the regular shadow and reflection passes. Mist is a bounded analytic scattering approximation.
- `--auriga-stress` keeps the torch active through the 10 second opening and pursuit. After the actors leave, a separate 18 second sweep exercises bright columns, shadows and floor reflections. Inspect the **load** row independently of the approach. Use `--auriga-benchmark NAME` for timing. It measures this workload only.

## Measurement

Use a fresh output directory with an existing parent. Run each command with the same build options, profile, display mode and GPU backend. Keep the window size constant. Commands assume the executable is on PATH.

```text
AlienResurrectionReborn --auriga --disc PATH --save-dir PROFILE --renderer hw --gpu-driver vulkan --auriga-benchmark paced-A
AlienResurrectionReborn --auriga --disc PATH --save-dir PROFILE --renderer hw --gpu-driver vulkan --headless --auriga-capture visual-A
AlienResurrectionReborn --auriga --disc PATH --save-dir PROFILE --renderer hw --gpu-driver vulkan --headless --auriga-capture visual-B --auriga-reference
python tools/validation/check_auriga.py paced-A
python tools/validation/check_auriga.py visual-A --compare visual-B --html comparison.html
```

- The benchmark uses the paced window loop. Esc interrupts the report. Camera controls and setting changes are locked. Frame times measure wall time between host frame ends. They include pacing. They do not measure monitor scanout or input latency. The first frame of each section has no preceding sample. A complete standard pass has 4736 intervals.
- Read `summary.txt`, `report.json` and `frames.csv` together. Late means more than the pacing period plus 1 ms. CPU preparation and submission columns include driver work and waits. A GPU duration is left null when unavailable. In a separate process set `REBORN_RQ_TIMING=1` in an empty working directory for optional Vulkan layer command timings in `ticks.csv`. These cover recorded command buffers only.
- Headless capture reads back the internal display target at scripted ticks. Its throughput is unrelated to paced FPS. B keeps the same renderer and route, omitting the flashlight cues. To compare optical streaks alone use `--lens-flares` and `--no-lens-flares` on otherwise identical passes. Use the HTML slider to wipe between matching frames. Keep the two directories next to the HTML file.
- To compare timings use `--compare paced-B` with the first report. Use `--identical` with two capture runs as a strict PNG check. Matching ticks alone do not imply bit-identical images, especially across different backends.
- `--auriga-hold` fixes the view at the midpoint of each shot while the world continues. `--auriga-sweep` pans rapidly around it. `--rt-backend software` selects software traversal in the hardware renderer. These are separate workloads with different visibility.

On Windows put [Auriga-Benchmark.cmd](../tools/validation/Auriga-Benchmark.cmd) and [check_auriga.py](../tools/validation/check_auriga.py) beside the executable with the disc in a sibling ISO folder. Double-click the command file for the standard pass. Arguments include `study`, `stress`, `hall`, `blast`, `short` (30 s), `ambush`, `dive`, `repeat` (two launches), `extended` (three), `endurance` (ten), `fixed`, `sweep`, `software`, `gpu`, `reference`, `capture` and `comparison`. Repeated launches keep OS and driver caches intact. They do not test leaks across multiple passes inside one process.

## Checking a changed rail

In a private working directory use the full `--auriga` call above with `--headless --frames 10700 --dump-ram 2200:hall.ram --dump-ram 3950:incident.ram --dump-ram 5700:corridor.ram --dump-ram 8550:dive.ram`. Then run `python tools/validation/check_auriga_camera.py hall.ram incident.ram corridor.ram dive.ram` with NumPy. The check reads the C keys, verifies timing and pitch, and intersects consecutive positions with local MAP triangles for all 13 tracks and expects the two actual water crossings near ticks 300 and 840 of the basin. The camera after attachment belongs to the guest. Optionally append `--chase hall.log` to the Python command, using the log of a separate `--auriga-hall --headless --trace-actors` run with the same US disc. This checks horizontal aim at the pursuer and both runners. The lab thresholds are 90% of chase ticks near the warrior and 50% including both runners. These are view-direction tests only. Discard the private RAM files after validation. Always inspect the actual rendered shots for near-plane and actor clipping. Use no more than 64 individual `--shot` requests per invocation.

See the [research log](research/2026-12-29-auriga-v3.md) for measured runs, rejected drafts and limitations.
