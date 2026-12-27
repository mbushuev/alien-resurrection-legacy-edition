# HD HUD spacing, actor colors and ECG • 27 December 2026

## Environment and baseline

PC only, branch `vanilla-restoration`, starting revision ab05fef. Previous private release 03cefdd kept. NTSC-U SLUS-00633, SDL 3.4.18, w64devkit GCC, CMake/Ninja Release private build in `build-vitalsui/fast`. Headless hardware Vulkan with the Modern profile, Russian UI, PGXP, isolated save directory per run. Vulkan reported AMD Radeon 880M, driver 26.11.2 in the first captures. Drive free space at start C/D/E in bytes 24602771456 / 206632910848 / 35818262528. No Steam Deck work.

The original 1280×720 section 6.1 frame 2180 had a 22 px horizontal and 18 px vertical margin, 244×64 vitals, 240×66 weapon, 160×36 flashlight and a variable-width quick item. The stamina housing reached the lower bevel. At 2×, the old 6-unit stamina gauge could exit before drawing its fill. The tracker used only 64% of its 156-unit height for contacts. Its corners were protected by the wide bezel. The old ECG evaluated peaks at fixed horizontal coordinates and animated a brightness sweep. Most accents were hardcoded green. The tint clipped disc RGB channels individually above 128.

## Rendering

- One unit equals viewport height / 720. All four edges use a rounded 28-unit margin. The main columns are 248 units wide, the default vitals and weapon cases 84 high, with a 15-unit content inset. Extra condition rows grow downwards by 37 each. Flashlight and item have a dedicated 8-unit gap. The UI measures the actual light key hint before placing the icon. Gauge bevels scale down at 1×.
- The guest word at 0x8010C550 provides RGB. Observed full colors were (90,173,48) in 8.4, (96,96,96) in 2.1, (41,120,120) in 6.1 and (126,132,41) in 9.3. Normalize against the highest channel, then apply to the green component of the emitted HUD only. Shared button artwork for consoles retains platform colors. Neutral warnings, critical red, infection amber and oxygen blue remain semantic. The first review exposed the background gun through the neutral panel. Anchor full opacity at the dimmest normal value (96), retain scene and slide fading, and darken behind the text.
- The tracker now has a 120-unit field in a 136-unit body (88.24%). Its aspect is still (54/43) × (320/368). Contact projection, eight native phases and the deployment clock are unchanged. Clip contact halos to the glass. The optional local asset is `ui_design/chrome/tracker_slim.png`. Older packs use the glass of the previous texture inside a narrow shared panel.
- In the requested separate Antigravity conversation «Эскиз Датчика Движения HUD» the text-only brief requested a matt graphite instrument, 5% rim, chamfers, unmarked glass, edge ticks and upper-right LED. Antigravity identified the maker as gemini-nano-banana-3. It reported HTTP 503 for its refinement. The first original 1024² JPEG (SHA-256 `4B6F5AA243AF5C4961C543C5E3E75A11DF2D2B1A1B2E8233A6F76AA000C0A134`) was converted without resizing using System.Drawing.Image.Save as PNG (`2BEA888BBAEF61E3DD92BE09D1EC70F5F0DE01D809C6A998DDC47A3F0F6A606A`). Use the visible texel region (142,205)..(882,819) with chamfered top and bottom strips. The original drawing is wider than target, so the renderer controls the aspect. No project files were uploaded. The optional artwork stays in the private pack.
- The display tick samples the visible player’s HP at +0x148. A 120-sample ring stores simulated P/QRS/T waves. Current injury, stamina and sprint set resting rate. HP loss produces a proportional short response in rate, amplitude and trace color. A heal never adds impact. Old waves keep their shape. The display is a game effect. It does not model real physiology or modify combat, saves or timing. Tracing and drawing are read-only, with actor/scene/load resets to prevent false damage.

## Experiments

The preliminary Vulkan captures at 4:3, 16:9 and 21:9 exposed the contrast issue above. Live scene 8.4 produced two HP drops of 491/4096. During initial testing a 25% scripted loss raised the immediate rate from 68 to 96.4. The first gray frame still showed baked green keyboard borders. These were replaced with tinted keyboard hints. The 12-case HUD vitals suite then passed on the fallback frame. Inset 2.1 suppressed the HUD from 3801 through 4556. Fade 8.4 suppressed it from 1826 through 2593. The previous green-only screenshot check now looks for a bright health fill above a dark gap, including silver. The 480p center check follows the new position. No re-run of the full 75-section survey is implied.


The mixed classic-panel and HD-text path exposed a separate layout bug. The stock packet group moved for widescreen but queued HD digits kept 4:3 X coordinates. Route only text drawing and measuring inside the stock panel through the disc routines so the group moves as one. Reserve a native health row plus infection and oxygen rows before adding the sprint strip. The classic battery is already drawn by the game. Compare against classic with HD text off only within those two numeric regions. Unrelated 3D pixels varied between runs.

The first run using digital Up with sprint left the rate at 68. Analog forward (`--stick 2010:190:128:0:128:128 --press 2010:sprint:190`) exercised the intended movement routine and raised it to 96.3 without taking damage. The first scrolling test compared the last visible peak across frames. A new peak at x=195 entered on the right, while the existing one moved from x=152 to 130 as intended. Now verify every old peak still on screen after 18 guest ticks. The first stamina pixel test sampled the icon and clamp. Test the interior from x=85 through 125 in 720p units, including a dark gap above and below. A separate GPU utilization query was unavailable in the restricted session. Timing here uses game ticks, without any throughput claims.

## Reproduction

Use GCC 16.1.0, CMake 3.31.6, Python 3.10.11 with Pillow and the local NTSC-U image. Build with `tools/build_windows.ps1`, local SDL3 prefix, generated private sources and the asset parent via `-LegacyAssets`. Each command requires a fresh output directory. With the optional asset omitted, the same code uses the shared panel. The recorded test writes individual silent frames. The private evidence includes a small encoder for OpenCV 5.0.0.

```powershell
python -B tools/validation/check_hud_layout.py EXE CUE LAYOUT --jobs 3 --record
python -B tools/validation/check_hud_vitals.py EXE CUE VITALS --jobs 3
python -B tools/validation/check_campaign_hud.py EXE CUE TRANSITIONS --jobs 3 --cases inset fade8
python -B encode.py LAYOUT/pulse HUD-ECG.mp4
```

All scripted damage, restoration, test inventory and forced simultaneous oxygen/infection were limited to disposable test processes. Section 8.4 uses the game's own infection and subsequent damage. Captures are from the game renderer. No system input events or new save slots were used in gameplay.


## Final package and checks

Private Windows package `AlienResurrectionLE-0.1.0-dev-4dd855d-windows-x64-private`, EXE SHA-256 `E04FCA9B76018DF1D7EFFD80B26C2604E125035E697D28A493F4B0267F78529D`. The loader confirmed the new texture was in use. The local package includes the original optional PNG and a HUD evidence directory. The private tests ran the stripped executable with SDL3 next to it.

- Vulkan passed 23 captured samples across six scenarios from 320×240 to 1707×960, including 640×480, 1280×720 and 1680×720. The lower gauge remains visible at 1×. Text at 320×240 is small. A consumable and two cards shared the same aligned right panel. The silver panel remained readable over the weapon. Each of three additional mixed-mode captures matched both native digit crops byte for byte with HD text off.
- D3D12 (Radeon 880M driver 32.0.32029.2010) passed `--driver direct3d12 --cases pulse kit attack air`. All 17 matching CSV rows including sampled RGB and pulse telemetry were identical across the two drivers. SDL noted missing optional PIX debug markers, which did not prevent rendering.
- On both backends section 8.4 had two live hits and reached a simulated 109.1 bpm. In the scripted 6.1 test, 100% to 75% to 19% HP raised the rate from 68 to a peak of 138.6. Healing to full did not add an impact. At tick 2740 the rate was 68.2. The 8-second silent clip covers ticks 2040..2518 in steps of two, including both hits and the start of recovery. Verified 240 decoded frames at 1280×720 and 30 fps. MP4 SHA-256 `58AA0D6A244D8C2FD584DDADA85CD926CE6A8852474E6CFBE94292A2855E7B37`.
- On the final package the two transition tests again passed at the exact same intervals. Coverage is for sampled layouts, not an exhaustive playthrough. PAL, all controller prompt variants, other languages and the entire campaign remain future coverage. No timing, AI, light transport or game content changes.

The private evidence zip passed CRC for 46 entries, including the patch, scripts, selected logs, reference art, samples and summaries. SHA-256 `788C6A2C53C90F99EE70DF975DBAC70102DF8F90A979F706961A14402C09DD92`. Verified preview PNGs with Pillow and compared CSV and MP4 bytes outside the build tree. No active test processes remained. Original profile config, quicksave, memory card and 03cefdd EXE hashes matched their starting values. The test snapshot was `vcheck/restore/in.state` only. Scratch inspection found 975 files totaling 1,931,898,508 bytes, no links and no tracked files. Before cleanup C/D/E free bytes 24578895872 / 206632910848 / 33235783680.


The guarded scratch cleanup completed and the path is absent. Final C/D/E free bytes 24578744320 / 206632910848 / 35170111488. Rechecked the released and previous executables and active profile files after cleanup. Preserved the private artwork and validation data, existing packages and unrelated research notes. No changes were made to system settings.
