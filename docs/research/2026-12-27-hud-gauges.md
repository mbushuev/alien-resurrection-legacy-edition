# HUD gauge brightness and state changes · 27 December 2026

## Setup and symptoms

Windows x64, SLUS-00633 USA disc. Source 7a382ec and private build 4dddfbc at the start. Fix 33eda77. No Steam Deck work. Initial free bytes C/D/E 24575778816 / 206632910848 / 35065671680. Scratch confined to `build-hudtones`. Tests use the hardware renderer on Radeon 880M (Vulkan 26.11.2), Modern preset with Russian keyboard prompts, 100% CPU, MSAA 1×, 2048² flashlight shadows, private pack from 4dddfbc and separate process-local profiles. No OS keys, real saves, device settings or config edits. Toolchain is the one from the [campaign survey](2026-12-27-hud-campaign-audit.md), including GCC 16.1.0, SDL 3.4.18, CMake 3.31.6, Python 3.10 and Pillow.

The health and weapon frames use the same material and opacity. Full-width highlights on two stacked gauges and the ECG made the upper left brighter than the rest, especially against an idle flashlight. In 4dddfbc the fill and pulse already turned amber at 50% health and red at 25%. The digits skipped amber. Sprint changed color only after exhaustion and snapped back to idle brightness when full. Positive HP below the first rounding boundary could show 0% and no fill. The underwater clock and infection clock displayed rounded-up numbers but selected alarms by truncating the same numbers.

## Changes

- Reuse the same palette for the bar and its warning ink. Keep the four actor colors and medical cross, frame opacity, the controller timing, battery, original HUD and save data intact. Reduce normal bar highlights and trace intensity. Injury still briefly warms the ECG, and the critical pulse remains visible.
- Health and ECG change together with the percentage at 50% and 25%. A positive health value displays at least 1% and the fill retains a visible tip. No change to HP or its loss and recovery.
- Modern sprint fill and icon warn in amber at 25% and red at 10% or during the existing exhausted state. The icon remains visible at zero. Sprint unlocks at the pre-existing 22% threshold. The final 15% eases back to idle brightness. These two warning thresholds are a presentation choice for the extra PC stamina feature.
- Oxygen stays blue and infection amber until either remaining timer displays 25% or less. Compute that percentage once per row. The timers continue to run independently.

## Method

The test starts each room independently. It uses actual analog sprint input for 365 ticks. For threshold tests only, guest-memory writes set HP in section 6.1 and register concurrent timers in 9.3. This avoids dependence on damage rolls. Separate regression cases use real attacks, infection and treatment, save/load, classic digits and movie transitions. No new continuous playthrough or independent emulator comparison. The four steady-state rooms use the same tick (2050), camera and 1280×720 resolution in both builds. A separate 320×240 test samples the last health sliver and refill. Y′ below is a mean of byte RGB weighted by 0.2126, 0.7152 and 0.0722 within matching fill rectangles. It is a screenshot comparison, not monitor luminance. See the script for coordinates and color tests.

| Character | Room | Full health Y′, old → new | Resting stamina Y′, old → new | Idle battery Y′ |
| --- | --- | ---: | ---: | ---: |
| Ripley | 8.1 | 172.66 → 124.75 | 128.52 → 101.00 | 111.52 |
| Call | 2.1 | 193.78 → 139.27 | 141.19 → 110.59 | 118.96 |
| DiStephano | 6.1 | 174.55 → 126.16 | 129.73 → 101.92 | 112.15 |
| Christie | 9.1 | 185.66 → 133.74 | 136.18 → 106.92 | 115.92 |

During setup, an uninitialized shell prefix stopped one command before launching the game. A redundant copy encountered the CMake-provided textures folder and stopped. Reused the existing staging textures. The restricted CIM memory query was unavailable. Disk space was measured separately. No system configuration changes were needed.

## Reproduction and observations

Build the private executable from the local disc using `tools/generate_local.py`. Use a MinGW Release build with the same localization and slim tracker pack on both sides. The packaged build used CMake's separate runtime output directory to avoid replacing an in-use test executable. The other 36 package files matched 4dddfbc by SHA-256. Give every test a new output directory.

```powershell
python -B tools/validation/check_hud_gauges.py OLD CUE OLD_OUT --baseline --jobs 2
python -B tools/validation/check_hud_gauges.py NEW CUE NEW_OUT --jobs 2
python -B tools/validation/check_hud_gauges.py NEW CUE DX_OUT --driver direct3d12 --jobs 2
python -B tools/validation/check_hud_layout.py NEW CUE LAYOUT --jobs 3
python -B tools/validation/check_hud_vitals.py NEW CUE VITALS --jobs 3
python -B tools/validation/check_campaign_hud.py NEW CUE MOVIES --jobs 3
```

With the gauge script, `--read` repeats analysis from existing logs and screenshots. Baseline records old behavior while still checking HP and timer inputs. Results by tick are in the [paired Vulkan CSV](2026-12-27-hud-gauges.csv). For the first 22 frames the unstripped development build identified itself as 7a382ec with the renderer changes in the working tree. The 22 matching packaged measurements agreed within one luma unit. The additional 320×240 checks ran on 4dddfbc and the final private binary 33eda77fb9a1. Final executable SHA-256 `85E9C71C6DAB147200F2F6B01150407F3323849A7372B7CC4C2C97F6A5914049`.

- All 24 Vulkan captures passed on the packaged build. Full health was about 28% dimmer across all four actors. The full health to idle battery ratio fell from 1.55–1.63 to 1.12–1.17. At rest the whole vitals panel fell by about 15%. Differing content density and backgrounds still produce differences. Bright alerts are intentional.
- Section 6.1 exercised 100, 51, 50, 26, 25 and 1 percent followed by a full heal. At 50% the sampled percentage changed from RGB 204/229/229 in the baseline to an amber 229/171/71 on the release. At one raw HP, the 320×240 sample changed from 11/16/16 to 246/167/150 and returned to cyan after healing.
- A real sprint produced amber at 2270 and red at 2320, with an empty slot and a red indicator at 2360. During recovery the icon and fill remained red at 2410, became amber at 2440 and were cyan again at 2480. At 2670 the resting brightness matched 1990.
- In the underwater test the infection and oxygen values at tick 2143 were 909/3600 and 685/2700. Both display 26%. The old build rendered both red. The new build displayed amber and blue respectively. At 2173 the two values were 897/3600 and 672/2700, both 25% and red.
- The six layout scenarios, three paired classic digit captures and twelve existing vitals scenarios passed. The two genuine HP drops in 8.4 still affected the ECG. Peak displayed pulse reached 109.1 during that attack. The classic battery and weapon digits matched the comparison path byte for byte.


The packaged build repeated all 24 captures on Direct3D 12 (Radeon 880M driver 32.0.32029.2010). Sampled RGB values and all six luma columns matched Vulkan. No full-frame equivalence or performance claim. The 17 transition regression fixtures met expectations on Vulkan, including the final exit to section 30.0, the 20.STR inset and the 8.4 fade. The 30.STR standalone case covers playback, with a separate synthetic return as in the previous survey. No HUD visibility logic changed.

## Evidence and cleanup

Private build `AlienResurrectionLE-0.1.0-dev-33eda77-windows-x64-private` next to the repository. Open `HUD-check/index.html` for the local comparison with 17 verified full-frame images and enlarged regions. The paired CSV SHA-256 is `898462a1353e30dad5a5da03cad457f2293750331f0101e9a1a61d7fba0620fd`. The CRC-checked `HUD-check/Validation.zip` contains 77 entries, 6606988 bytes, SHA-256 `380b3f9c6bfd7fa1d8736612538ed00c683b2b5cd0f1f5db82d4bb1c71d9870a`. Includes driver reports, paired actor and 240p samples, source patch, scripts, movie and layout reports, and per-case log excerpts. No disc data, binaries or screenshots go to the repository.

Before cleanup the isolated tree contained 597 files, 735515079 bytes, including a byte-identical staging copy of the 37 released files. C/D/E free bytes were 24576581632 / 206632910848 / 27929284608. Other disk activity during the session exceeded the test tree size. No attribution or cleanup outside the test tree. All test processes finished. The initial check of config.ini detected a change from 7BBA39C5 to 01C1DABF at 13:44:49. An independent 4dddfbc process was active outside the test tree. All test jobs used headless mode, which skips the interactive config load, and explicit private save directories. Left the running session and current settings intact. The quicksave and card matched the original hashes 5DB7575F and 05C87C54. No simulated system inputs or test settings to restore.

Confirmed removal of `build-hudtones`. Free C/D/E bytes after cleanup were 24576086016 / 206632910848 / 28666585088. Verified the retained executable hashes and player files again. Future checks can compare live PAL timing and non-PC input labels if those targets change.
