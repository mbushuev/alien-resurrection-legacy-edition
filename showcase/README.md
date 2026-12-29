# MERIDIAN

A two-minute, continuous camera study in the Reborn Engine. A maintenance light comes on in a dark research station. Follow the intake duct, a pressure release and an electrical fault to Gate 07. As the interlock opens the shot moves into the cooling court. The last bank of lights comes on in sequence.

All meshes, moving parts, materials and machine sounds are generated locally. There is no video playback, music, network access, disc, game executable or game data dependency. The demo contains brief electrical flashes and pulsing red lights. The output is SDR with a true-black toe. For a clean presentation use a dark room and disable any display-side black lift.

## Run

Launch `RebornShowcase.exe` on Windows or `./RebornShowcase` on Linux. Keep the shaders directory beside the executable. Vulkan is required. The default is a clean looping 1280×720 window. Start with `--fullscreen --once` for a single presentation. The scene follows wall time even when rendering is slower than the display.

| Control | Action |
| --- | --- |
| Space | Freeze or resume the camera, machinery, lighting and audio |
| Tab | Take control at the current pose, or return to the saved shot and time |
| Mouse, WASD, Q / E, Shift | Look, fly, descend / ascend and move faster in free camera |
| F, O | Toggle the flashlight or operate Gate 07 in free camera |
| Left / Right, R | Seek five seconds or restart |
| L, P, H | Technical labels, live frame rate and average frame time, controls |
| C | Compare direct light on the left with the full rendering on the right |
| U | Switch between automatic and native internal resolution |
| F11, F12 | Toggle fullscreen or save a PNG in the working directory |
| Esc | Exit |

The direct view uses the same camera, scene, lighting events and frame time. It omits contact filtering, specular highlights, reflected geometry, volumetric scattering, bloom and display grading. The divider and legend appear only with comparison enabled. Free camera is for inspecting the scene. The gate and outer bounds constrain movement, but props have no gameplay collisions.

| Time | Subject |
| --- | --- |
| 00–09 | Dark adaptation and practicals |
| 09–25 | Moving flashlight, cargo, shadows cast across the rail and bulkhead |
| 25–42 | Intake blades sweeping through the light volume |
| 42–55 | Steam emerging from the pressure manifold |
| 55–69 | Arcing switchgear and emergency beacons |
| 69–82 | Low tracking shot over wet steel |
| 82–99 | Gate 07 opening onto a foggy yard |
| 99–120 | Floodlights, spinning air return, steam, sparks and reflected light |

The automatic interactive mode budgets up to 1920 × 1080 pixels for the 3D buffers while preserving the display aspect. The final image and controls use the window resolution. Use `--native` for 1:1 scene buffers. The volume integral is evaluated separately and reconstructed against scene depth. Offline capture, F12 and benchmark renders use the requested full dimensions. For diagnosis, `--look-back` reverses the view, `--clear-air` removes atmosphere and `--dry` suppresses wet reflections.

Desktop game builds with SDL 3.4 and glslc can also run this scene through `AlienResurrectionReborn --facility`. That mode binds the Stage 6 game pipelines. The independent package is the disc-free public demo. See [AURIGA](../docs/AURIGA.md) in the repository for the separate game asset showcase.

## Capture

Run from a writable directory. The destination must be new. No existing frames are replaced.

```sh
RebornShowcase --showcase --start 25 --labels --performance
RebornShowcase --explore --start 93
RebornShowcase --stills frames --size 1920x1080
RebornShowcase --capture gate --start 84 --end 96 --fps 30 --size 1920x1080
RebornShowcase --capture full --fps 24 --size 1280x720
```

F12 reads the final render target at the current window pixel size. Automated capture renders each sample at the requested size, including any enabled overlays. It uses exactly spaced times starting at the selected second and excluding the end. Stills sample 20 fixed moments across the whole show. PNG writing waits for GPU readback, so offline capture speed includes encoding and disk I/O. Audio plays only during live viewing. Allow several GB for a full PNG sequence. Stop with Ctrl+C if needed.

## Build from source

From the repository root with CMake 3.20+, Ninja, a C++17 compiler, SDL 3.4+ and glslc on PATH, run

```sh
cmake -S . -B build-showcase -G Ninja -DREBORN_SHOWCASE_ONLY=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-showcase
ctest --test-dir build-showcase --output-on-failure
cmake --install build-showcase --prefix ./Meridian
```

Use `-DSDL3_DIR=<prefix>/lib/cmake/SDL3` if SDL is outside the search path. The standalone option exits configuration before any game configuration or generated code is examined. The Windows package includes SDL3.dll. Linux uses the installed SDL3 library.

Reborn's native mesh path uses the production SDL GPU device and shader creation, reverse-Z receiver-plane contact filtering, micro-normal and GGX functions, glow pyramid, OLED grade and presentation shader. It renders the scene again from a reflected camera for wet surfaces and integrates visibility along each view ray for the shafts. This demo uses shadow maps and a planar reflection. It is not a hardware ray tracing benchmark.

## Independent benchmark

`RebornShowcase --benchmark --size 1280x720` renders 12 warm-up frames, waits for the GPU, then times 900 separate fixed-step samples, including final GPU completion. No interactive inputs, sound, overlays, PNG readback, display sync or cinematic camera keys enter the measured run. This reports offscreen throughput on the selected device. Resolution is the only accepted benchmark option. Use `--self-test` for the CPU-only route, state and isolation checks.

Original facility and direction for Reborn by @mbushuev. See the supplied notices for the renderer, Dear ImGui and SDL.
