# HDR and OLED output

In the launcher or F2 open Settings → HDR / OLED. In F2 the line under Output mode reports the current encoding. To compare runs keep the same OS display state and use the same monitor. Switching the Windows HDR setting also changes how Windows displays ordinary SDR windows.

| Request | Output if supported |
| --- | --- |
| Auto | Prefer extended linear scRGB. Try HDR10 PQ when scRGB is unsupported. |
| SDR | Original SDR presentation with optional manual trim. |
| scRGB | Extended linear Rec.709 RGB, FP16. On Windows 1.0 represents 80 cd/m². |
| HDR10 PQ | Rec.2020 primaries, ST 2084 absolute transfer and a 10-bit swapchain. |

An HDR mode needs an HDR-enabled SDL window, a compatible GPU composition and format, and the hardware renderer. Otherwise the renderer selects SDR. No OS display option is changed. The OS and panel may apply additional processing. The Windows Vulkan route has [measurements](../research/2026-12-30-hdr.md). Other platforms still need validation.

## Calibration

1. Use the in-game F2 calibration chart in the intended viewing conditions. Press Up or Down to select a control, Left or Right to adjust, Esc to return. Reset display settings leaves the rest of the profile alone.
2. The first row begins with zero, then 0.005 through 1.28 cd/m² doubling each step. Adjust Near black carefully. Zero stays zero. The next rows show a neutral ramp and 18% grey, paper white, HUD white and black. Defaults are 120 cd/m² paper and 100 cd/m² HUD. Reduce paper white first if the whole HDR scene seems too bright.
3. Set the peak for the display. The default 800 cd/m² is a starting point. The fourth row shows an absolute highlight ramp with a smaller scene response below it. Highlight roll-off and exposure alter the response. The next row steps from 60% to 100% of peak with the last two patches intentionally equal. The last two rows show saturated and dark RGB gradients. On SDR the bright rows are compressed for inspection only.
4. Leave exposure at 0 EV and Near black at zero when comparing the defaults. There is no automatic exposure. Manual trims affect modern gameplay. HD text and UI are separate. Movies retain SDR range.

## Reproduction

Pass `--output auto`, `--output sdr`, `--output scrgb` or `--output pq` on top of the [AURIGA](../AURIGA.md) launch arguments. Compare `report.json` output.composition, window_hdr, sdl_format, color and actual dimensions. Run the display test independently of captures.

```
python tools/validation/check_auriga.py RUN --require-fullscreen --require-output pq
python tools/validation/check_auriga.py RUN --compare SDR_RUN
```

For diagnostic captures use a separate writable profile, the owner's game disc and the hardware renderer. From the runtime folder use the following options on the executable.

```
--auriga --disc ../ISO --save-dir TEST --renderer hw --gpu-driver vulkan --headless --auriga-capture PROOFS --hdr-proof
--auriga-hall --disc ../ISO --save-dir TEST --renderer hw --gpu-driver vulkan --headless --auriga-capture CHART --hdr-proof --calibration
```

PNG is a tone-mapped SDR preview. Each companion .png.rgba16f holds row-major RGBA in little-endian half floats with the same dimensions. RGB is linear Rec.709 in cd/m² after the display shoulder. The first chart also records the two GPU transfer functions in .scrgb16f and .pq16f before display quantization. Check with Python, NumPy and Pillow.

```
python tools/validation/check_hdr.py PROOFS --json measurements.json
python tools/validation/check_hdr.py CHART --chart --json chart.json
```

The report includes absolute luminance histogram bins, black and peak counts, invalid output checks, highlights above paper, and per-frame minima and maxima. Use `--subset` only for retained evidence. The test cannot detect values already lost in the native page, non-finite values already sanitized by the shaders, panel clipping, or driver tone mapping. See [transport limitations](TRANSPORT.md).
