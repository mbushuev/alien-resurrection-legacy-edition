# Graphics preview

Choose **Play mode** at first launch or from the main menu. Reborn
selects 16:9, 2× rendering, filtered textures with mipmaps, high contrast
lighting, mouse look, HD features and the [USA gameplay clock](LEGACY.md).
Vanilla restores 4:3 and the original timing.

### Choosing a Path Tracing backend

Under **Tracing method → Path Tracing**, use **Path Tracing backend** in the launcher or F2 on Windows and Linux.

* **Auto (RT)** prefers Vulkan Ray Query on the device selected by SDL. Without a usable module, driver or hardware feature set, the game keeps Path Tracing and uses shader traversal. F2 shows the active result as Auto · RT or Auto · Software.
* **Software** uses the GPU's regular shaders, including on Direct3D 12. It keeps the same shadow, light and reflection settings. It can cost more GPU time. Small differences at triangle edges are possible.
* Restart the game to change backend. Use `--rt-backend software` to troubleshoot a driver that fails during play, or `--rt-backend auto` to try RT again. The profile stores `rt_backend` under `[video]`. The older `--renderer sw` switch selects a different rasterizer and is unrelated.

A fresh Reborn preset enables Path Tracing. Existing profiles keep their lighting choices. Full section acceleration needs a supported map. Other rooms use the local path. On macOS traversal stays in shaders.

For a one-time run, pass `--profile reborn` (also `--profile modern`) for current Reborn or
`--profile vanilla` for Vanilla before other switches. The older
`--profile legacy` command reproduces the Stage 3 comparison without
the newer interface, mouse look, widescreen or lighting. Add
`--original-rate` to that command to isolate graphics.
A manual change outside a preset produces a Custom configuration. Extras are
excluded unless explicitly enabled. Older modifier values are read but stay
inactive until the Extras switch is turned on. A command-line modifier such as
`--automap` enables that option for the run.

## Changing settings while playing

The hardware renderer applies VSync, display and movie scaling, downsampling,
colour depth, dithering and PGXP depth options immediately. Resolution, MSAA,
texture filter, nearest texture cache, mipmaps and anisotropy apply together
when you close F2. The renderer waits for pending GPU work, preserves both
display pages and reloads the 16-bit VRAM image. The first use of a new
sample count may pause the game to compile graphics pipelines. Each sample
count is cached until exit. Changing only resolution or MSAA keeps decoded
textures and relief maps. The renderer rechecks VRAM contents on reuse.
Changing the texture filter, cache, mipmaps or anisotropy rebuilds the cache.
Graphics API and Skip intro movies apply at the next launch.

## Choosing a configuration

For more detail at a distance, try this command from the Windows package.

```powershell
.\AlienResurrectionReborn.exe --profile legacy --scale 4 --texture-filter mmpx2 --anisotropy 8 --msaa 2 --downsample lanczos
```

| Control | Command-line values | Scope |
| --- | --- | --- |
| Internal resolution | `--scale 1` through `--scale 8` | Colour and depth memory grow with the square of the multiplier. |
| Projection | `--aspect 16:9 --fov 80` | Optional wide view. Weapon framing stays at the original distance. |
| Geometry | `--pgxp --pgxp-cpu --pgxp-cull` | Subpixel projection, CPU tracking and precise winding. |
| Recovery | `--pgxp-cache --pgxp-tolerance 2` | Same-frame unambiguous projections. Tolerance accepts 0 to 16 pixels. Zero disables the check. |
| World occlusion | `--no-pgxp-depth` turns it off | On by default with PGXP CPU. Opaque, tracked world surfaces and validated texture grids use depth. Restart after changing. |
| Extended depth | `--pgxp-depth` | Experimental. Includes estimated and semi-transparent geometry. Blended samples do not write depth. |
| Edge coverage | `--msaa off/2/4/8` | Uses the highest supported count up to the request. |
| Supersampling | `--downsample off/box/lanczos` | Select a higher internal resolution than the displayed image. |
| Shading | `--true-color` or `--dither` | 8-bit channels or PS1 matrix dithering on eligible 15-bit draws. |
| Presentation | `--scaler` and `--fmv-scaler` | Independent nearest, bilinear, bicubic and lanczos filters. |
| 3D surfaces | `--texture-filter nearest/bilinear/mmpx2/mmpx4/jinc2` | Atlas-clamped regions. MMPX runs on cache upload. JINC2 filters magnification. |
| Surface cache | `--texture-cache --mipmaps --anisotropy off/2/4/8/16` | Filtering activates the cache. Anisotropy enables mipmaps. |
| Backend | `--gpu-driver vulkan` or `--gpu-driver direct3d12` | Windows. Check the log for actual sample count and device. |

In USA Reborn 60 Hz gameplay the renderer spreads bursts of new
textures over multiple refreshes. The weapon and large surfaces have
priority. Until a region is ready the renderer samples the original
VRAM, so fine filtering may appear a few frames later. The cache keeps
active regions within the same 64 MiB payload limit. See the
[section tests](research/2026-12-26-streaming.md).

Choose a single value wherever slashes separate alternatives. F2 exposes the
same graphics options during play. Changes requiring new render targets,
samplers or shader settings are marked for next start. The discrete mode
selector is available in the launcher. Settings are persisted in `config.ini`.
The launcher's optional upstream CPU boost changes game timing. Leave it off
for comparisons.

## Reproducing the tests

Use a fresh destination for each command. Supply a local executable and USA CUE.
The route includes synthetic input, a skip to the menu and 3230 VBlanks. It
defaults to basic PGXP at 4×. Later flags override those defaults.

```text
python -B tools/check_vanilla.py EXE CUE SMOKE_DIR
python -B tools/compare_timing.py --check
python -B tools/validation/graphics_route.py EXE CUE ROUTE_DIR --profile legacy --skip-intro --gpu-driver vulkan
python -B tools/validation/graphics_route.py EXE CUE WIDE_DIR --aspect 16:9 --fov 80 --pgxp-cpu --pgxp-cull --pgxp-depth --gpu-driver direct3d12
```

[Research, reproduction commands and measurements](research/2026-12-26-renderer.md)
describe the independent DuckStation reference and limitations. Original game
files, firmware, screenshots and recordings stay local. Run
`python -B tools/compile_shaders.py` after changing GLSL. Commit the generated
header together with the sources.

## First USA demo

PGXP CPU mode retains the game's colour subdivisions on sloping surfaces.
Nearby cells share projected vertices, fractional UVs and the parent atlas
tile. On USA, the first-person pass retains camera-relative precision during
mouse turns. Recoil and walking still use the current animation. The
`--trace-pgxp` log adds `pose` rows with frame, guest root XYZ and corrected
root XYZ in Q12. The `world` rows report frame, world vertex corrections,
validated texture cells and depth-tested triangles submitted for drawing.
The enhanced 4:3 view uses the central 364×224 picture on the game's
384×240 scan. The Vanilla preset keeps its existing framing.

For a hands-off comparison use a fresh destination and a local recording
created with `capture_duck.py --gpu --demo`. Allow about 8 GB for 4× PNGs.
The Python analysis uses NumPy and OpenCV.

```text
python -B tools/validation/demo_capture.py EXE CUE DEMO_DIR --scale 4 --gpu-driver vulkan --pgxp-cpu --pgxp-cull --true-color --trace-pgxp
python -B tools/validation/demo_compare.py compare REFERENCE.mp4 DEMO_DIR --csv PAIRS.csv
```

The [demo measurements](research/2026-12-26-demo.md) cover lighting,
animation cadence and the distinction between clipped and untracked
vertices. Image captures and profiles stay outside version control.
